/**
 * @file document.cc
 * @brief Implements live document operations for C++ and XML views.
 */

#include "document.h"

#include "../view/base/element-group.h"

#include <algorithm>
#include <set>

namespace XOS::UI::Builder {

/**
 * @brief Create an independent native component tree without a window or script engine.
 * @param xml UTF-8 markup containing exactly one root element.
 * @param error Diagnostic on failure, cleared on success.
 * @param options Optional component registry, themes, asset base and action handlers.
 * @return Shared detached root or null if any node fails validation.
 */
std::shared_ptr<Element>
FromXml(std::string_view xml, std::string& error, const LayoutOptions& options) {
    return BuildLayoutXml(xml, options, error);
}

/**
 * @brief Locate the outermost document containing the event source.
 * @param event Event borrowed during synchronous dispatch.
 */
Document::Document(const ViewEvent& event) {
    /*
     * Pin the root after walking the borrowed parent chain on the UI thread.
     */
    auto* view = &event.GetTarget();
    while (view->GetParent()) {
        view = view->GetParent();
    }
    root_ = view->weak_from_this().lock();
}

/**
 * @brief Find a node within this document, including its root.
 * @param id Literal nonempty identifier.
 * @return Shared element or null if no node matches.
 */
std::shared_ptr<Element> Document::GetElementById(std::string_view id) const {
    if (!root_ || id.empty()) {
        return {};
    }
    if (root_->GetId() == id) {
        return root_;
    }

    /*
     * Leaf components cannot contain further matches.
     */
    auto* group = dynamic_cast<ElementGroup*>(root_.get());
    return group ? group->FindViewById(id) : nullptr;
}

/**
 * @brief Build and append a child in one operation.
 * @param parent Requested parent within the document.
 * @param node Declaration of the child subtree.
 * @param error Output diagnostic.
 * @param options Component registry and layout bindings.
 * @return New root or null when construction or insertion fails.
 */
std::shared_ptr<Element> Document::AppendChild(
    Element&             parent,
    const LayoutNode&    node,
    std::string&         error,
    const LayoutOptions& options) const {
    return Insert(parent, nullptr, &node, nullptr, error, options);
}

/**
 * @brief Insert a new subtree immediately before the requested sibling.
 * @param sibling Attached anchor element.
 * @param node Child declaration.
 * @param error Output diagnostic.
 * @param options Component registry and layout bindings.
 * @return Attached root or null on failure.
 */
std::shared_ptr<Element> Document::InsertBefore(
    Element&             sibling,
    const LayoutNode&    node,
    std::string&         error,
    const LayoutOptions& options) const {
    if (!sibling.GetParent()) {
        error = "Cannot insert before a detached element or document root";
        return {};
    }
    return Insert(*sibling.GetParent(), &sibling, &node, nullptr, error, options);
}

/**
 * @brief Attach the original native tree, preserving its event handlers and identity.
 * @param parent Requested container in this document.
 * @param child Shared detached component tree.
 * @param error Output diagnostic.
 * @return Attached root or null without mutating the document on validation failure.
 */
std::shared_ptr<Element> Document::AppendChild(
    Element&                        parent,
    const std::shared_ptr<Element>& child,
    std::string&                    error) const {
    return Insert(parent, nullptr, nullptr, child, error, {});
}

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
std::shared_ptr<Element> Document::Insert(
    Element&                 parent,
    Element*                 before,
    const LayoutNode*        node,
    std::shared_ptr<Element> child,
    std::string&             error,
    const LayoutOptions&     options) const {
    error.clear();

    /*
     * Retain the destination and recheck membership after user constructors run.
     */
    auto       group   = std::dynamic_pointer_cast<ElementGroup>(parent.weak_from_this().lock());
    const auto belongs = [&] {
        for (auto* p = &parent; p; p = p->GetParent()) {
            if (p == root_.get()) {
                return true;
            }
        }
        return false;
    };
    if (!group || !parent.AcceptsLayoutChildren() || !belongs() || before == root_.get()) {
        error = "Target must be a container in this document";
        return {};
    }

    /*
     * Keep the anchor alive even if a controller removes it during the build.
     */
    auto anchor = before ? before->weak_from_this().lock() : nullptr;
    if (node) {
        child = BuildLayout(*node, options, error);
        if (!child) {
            return {};
        }
    }
    if (!child || child->GetParent() || child->GetElementHost() || child == root_) {
        error = "Expected a detached subtree distinct from the document root";
        return {};
    }
    if (!belongs() || (before && (!anchor || anchor->GetParent() != group.get()))) {
        error = "Insertion target moved during construction";
        return {};
    }

    /*
     * Borrow incoming identifiers only for validation. The tree remains unchanged
     * until all duplicates have been ruled out.
     */
    std::set<std::string_view> ids;
    const auto collect = [&](auto&& self, const Element& view, bool adding) -> bool {
        /*
         * Reject duplicates within the incoming subtree and collisions with the document.
         */
        const auto id = view.GetId();
        if (!id.empty() && (adding ? !ids.insert(id).second : ids.contains(id))) {
            error = "duplicate id '" + std::string(id) + "'";
            return false;
        }
        if (auto* container = dynamic_cast<const ElementGroup*>(&view)) {
            for (const auto& item : container->GetChildren()) {
                if (!self(self, *item, adding)) {
                    return false;
                }
            }
        }
        return true;
    };
    if (!collect(collect, *child, true)) {
        return {};
    }
    if (!ids.empty()) {
        /*
         * A document may start at a nested panel. Check the enclosing window as well.
         */
        const Element* top = root_.get();
        while (top->GetParent()) {
            top = top->GetParent();
        }
        if (!collect(collect, *top, false)) {
            return {};
        }
    }

    /*
     * Resolve the final index after all constructors and validation have finished.
     */
    const auto children = group->GetChildren();
    const auto pos      = anchor ? std::ranges::find(children, anchor) : children.end();
    if ((anchor && pos == children.end()) || !group->InsertChild(pos - children.begin(), child)) {
        error = "Could not attach child to the requested container";
        return {};
    }
    return child;
}
}
