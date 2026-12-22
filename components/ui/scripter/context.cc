/**
 * @file context.cc
 * @brief Maintains element identity and retires trees at lifetime boundaries.
 */

#include "context.h"
#include "dom-node.h"

namespace XOS::UI::Scripter::Detail {
/**
 * @brief Reuse the wrapper for a live element in this context.
 * @param element Shared native instance or null.
 * @return An identity-preserving wrapper or null.
 */
NodeRef Context::Wrap(std::shared_ptr<Element> element) {
    if (!element) {
        return {};
    }

    /*
     * Reuse the weak cache entry while the interpreter still has a reachable wrapper.
     */
    auto& slot = nodes_[element.get()];
    if (auto existing = slot.lock()) {
        return existing;
    }

    /*
     * The wrapper retains the element, never the session.
     */
    auto node      = std::make_shared<DomNode>();
    node->context_ = weak_from_this();
    node->element_ = std::move(element);
    slot           = node;
    return node;
}

/**
 * @brief Recover a shared element after checking context ownership.
 * @param node Native wrapper supplied by the caller.
 * @return The original native element.
 * @throws std::exception If the handle is foreign, invalid or disposed.
 */
std::shared_ptr<Element> Context::Resolve(const NodeRef& node) {
    if (!node || node->context_.lock().get() != this) {
        throw std::invalid_argument("Expected an element from this UI session");
    }
    return node->Require();
}

/**
 * @brief Acquire a live session for the duration of a binding call.
 * @param weak Weak reference captured by the interpreter.
 * @return A strong reference for this call.
 * @throws std::runtime_error If teardown has started.
 */
std::shared_ptr<Context> Lock(const WeakContext& weak) {
    /*
     * Keep the owner alive through this operation even if a callback closes the window.
     */
    auto owner = weak.lock();
    if (!owner || !owner->active_) {
        throw std::runtime_error("UI session closed");
    }
    return owner;
}

/**
 * @brief Unsubscribe a retired subtree and drop obsolete wrappers.
 * @param tree Shared subtree to retire, or null for an empty document.
 * @param dispose False when removing a node for later reuse.
 */
void Context::ReleaseTree(const std::shared_ptr<Element>& tree, bool dispose) {
    if (!tree) {
        return;
    }

    /*
     * Check the parent chain without building an index over the entire scene.
     */
    auto belongs = [&](const std::shared_ptr<Element>& element) {
        for (auto view = element.get(); view; view = view->GetParent()) {
            if (view == tree.get()) {
                return true;
            }
        }
        return !element;
    };
    std::erase_if(
        listeners_, [&](const auto& entry) { return belongs(entry.second.owner_.lock()); });
    if (!dispose) {
        return;
    }

    /*
     * Preserve the tree until all descendant wrappers have been invalidated.
     * An old wrapper must never resolve to a new instance at a reused address.
     */
    std::erase_if(action_sources_, [&](const auto& entry) { return belongs(entry.second.lock()); });
    std::erase_if(nodes_, [&](const auto& entry) {
        auto node = entry.second.lock();
        if (!node) {
            return true;
        }
        if (!belongs(node->element_)) {
            return false;
        }
        node->element_.reset();
        return true;
    });
}

/**
 * @brief Replace the current content after checking the candidate root.
 * @param element Shared top-level view for the new document.
 * @throws std::exception If the root is null, parented or rejected by the host.
 */
void Context::Mount(std::shared_ptr<Element> element) {
    if (!element || element->GetParent()) {
        throw std::invalid_argument("Expected a root element");
    }
    if (element == root_) {
        return;
    }
    if (host_ && !host_->SetRoot(element)) {
        throw std::runtime_error("Cannot replace window content");
    }
    ReleaseTree(root_);
    root_ = std::move(element);
}

}
