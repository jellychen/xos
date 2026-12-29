/**
 * @file document.h
 * @brief Access and modify a retained UI tree by element ID.
 */

#ifndef XOS_UI_BUILDER_DOCUMENT_H
#define XOS_UI_BUILDER_DOCUMENT_H

#include "layout-builder.h"
#include "../view/base/element-host.h"
#include "../view/base/element-group.h"

namespace XOS::UI::Builder {

/**
 * @brief A document keeps its root alive. Construct it inside callbacks to avoid ownership cycles.
 */
class Document {
public:

    /**
     * @brief Initialize the document with the supplied root.
     * @param root Root of the hierarchy.
     */
    explicit Document(std::shared_ptr<Element> root) : root_(std::move(root)) {
    }

    /**
     * @brief Initialize the document with the supplied host.
     * @param host Host.
     */
    explicit Document(const ElementHost& host) : Document(host.GetRoot()) {
    }

    /**
     * @brief Locate the outermost document containing the event source.
     * @param event Event borrowed during synchronous dispatch.
     */
    explicit Document(const ViewEvent& event);

    /**
     * @brief Borrow the document's retained root element.
     * @return Shared element, or null if unavailable.
     */
    [[nodiscard]] const std::shared_ptr<Element>& Root() const noexcept {
        return root_;
    }

    /**
     * @brief Find a node within this document, including its root.
     * @param id Literal nonempty identifier.
     * @return Shared element or null if no node matches.
     */
    [[nodiscard]] std::shared_ptr<Element> GetElementById(std::string_view id) const;

    /**
     * @brief Only #id selectors are supported. Use GetElementById for a literal identifier.
     * @param selector Selector.
     * @return Shared t, or null if unavailable.
     */
    template <class T = Element>
    [[nodiscard]] std::shared_ptr<T> QuerySelector(std::string_view selector) const {
        if (!selector.starts_with('#')) {
            return {};
        }
        return std::dynamic_pointer_cast<T>(GetElementById(selector.substr(1)));
    }

    /**
     * @brief Build before attaching. Pass the same layout options for custom factories, actions and
     * themes.
     * @param parent Parent.
     * @param node Node being processed in the hierarchy.
     * @param error Receives diagnostic text on failure.
     * @param options Configuration for this request.
     * @return Shared element, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<Element> AppendChild(
        Element&             parent,
        const LayoutNode&    node,
        std::string&         error,
        const LayoutOptions& options = {}) const;

    /**
     * @brief Attach a previously constructed subtree without rebuilding it.
     * @param parent Container in this document.
     * @param child Detached root, retained by the parent on success.
     * @param error Diagnostic on failure, cleared on success.
     * @return The same root or null if insertion is invalid.
     */
    [[nodiscard]] std::shared_ptr<Element>
    AppendChild(Element& parent, const std::shared_ptr<Element>& child, std::string& error) const;

    /**
     * @brief Insert a new subtree immediately before the requested sibling.
     * @param sibling Attached anchor element.
     * @param node Child declaration.
     * @param error Output diagnostic.
     * @param options Component registry and layout bindings.
     * @return Attached root or null on failure.
     */
    [[nodiscard]] std::shared_ptr<Element> InsertBefore(
        Element&             sibling,
        const LayoutNode&    node,
        std::string&         error,
        const LayoutOptions& options = {}) const;

private:

    /**
     * @brief Shared root keeping the target tree alive for ID lookup and editing.
     */
    std::shared_ptr<Element> root_;

    /**
     * @brief Validate the destination and the complete ID set before a single insertion.
     * @param parent Requested container.
     * @param before Optional sibling, null for append.
     * @param node Optional declaration to build instead of using an existing child.
     * @param child Shared subtree when no declaration is supplied.
     * @param error Output diagnostic.
     * @param options Component options used only when building a declaration.
     * @return Attached root or null on failure.
     */
    [[nodiscard]] std::shared_ptr<Element> Insert(
        Element&                 parent,
        Element*                 before,
        const LayoutNode*        node,
        std::shared_ptr<Element> child,
        std::string&             error,
        const LayoutOptions&     options) const;
};

/**
 * @brief Create an independent native component tree without a window or script engine.
 * @param xml UTF-8 markup containing exactly one root element.
 * @param error Diagnostic on failure, cleared on success.
 * @param options Optional component registry, themes, asset base and action handlers.
 * @return Shared detached root or null if any node fails validation.
 */
[[nodiscard]] std::shared_ptr<Element>
FromXml(std::string_view xml, std::string& error, const LayoutOptions& options = {});

/**
 * @brief Resolve a typed target inside the current event's view tree, with no global registry.
 * @param event Input or control event being dispatched.
 * @param id Stable identifier for the target.
 * @return Shared element, or null for a missing ID or mismatched type.
 */
template <class T = Element>
[[nodiscard]] std::shared_ptr<T> Find(const ViewEvent& event, std::string_view id) {
    return std::dynamic_pointer_cast<T>(Document(event).GetElementById(id));
}

}  // namespace XOS::UI::Builder

#endif  // XOS_UI_BUILDER_DOCUMENT_H
