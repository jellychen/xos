/**
 * @file ir-node.h
 * @brief Defines nonvirtual first-child/next-sibling links for syntax graphs.
 */

#ifndef GLSL_IR_NODE_H
#define GLSL_IR_NODE_H

#include <unordered_set>
#include <vector>
#include "ir-child-role.h"
#include "ir-node-kind.h"
#include "ir-source-location.h"
#include "ir-source-span.h"

namespace GLSL {

/**
 * @brief Common node identity, source coordinates and intrusive syntax links.
 *
 * Each attached object occupies one position in a child list. Use IrChildOccurrence for additional
 * positions of a shared node, or for a null entry in an aggregate sequence. Traverse a child list
 * with GetChild and GetSibling, and call GetTarget on each entry to obtain its semantic node.
 *
 * Callers keep all nodes and occurrence objects at stable addresses. Detach incoming links before
 * destroying a node individually, and keep shared targets alive while any occurrences refer to
 * them. Reclaiming an entire arena does not walk links. Constant subtrees and type parameters form
 * separate metadata graphs.
 *
 * @par GLSL example
 * The two statements in `{ x = y; return; }` are sibling entries of one block. The assignment
 * itself connects its destination and value through LEFT and RIGHT child roles.
 */
class IrNode {
public:

    /**
     * @brief Prevents duplicating intrusive links and node identity.
     */
    IrNode(const IrNode&) = delete;

    /**
     * @brief Prevents assigning intrusive links and node identity.
     */
    IrNode& operator=(const IrNode&) = delete;

    /**
     * @brief Prevents relocation while other nodes retain pointers.
     */
    IrNode(IrNode&&) = delete;

    /**
     * @brief Prevents relocation by move assignment.
     */
    IrNode& operator=(IrNode&&) = delete;

    /**
     * @brief Returns the concrete family used for nonvirtual dispatch.
     * @return Concrete node family tag.
     */
    IrNodeKind GetKind() const noexcept {
        return kind_;
    }

    /**
     * @brief Resolves a child-list entry to its semantic node.
     * @return This node for a direct entry, the referenced node for a shared entry, or null for an
     * empty aggregate sequence entry.
     */
    IrNode* GetTarget() noexcept;

    /**
     * @brief Resolves a child-list entry through a const graph.
     * @return Borrowed const semantic node, or null for an empty sequence entry.
     */
    const IrNode* GetTarget() const noexcept;

    /**
     * @brief Tests whether this object is a typed semantic node.
     * @return True for symbols, constants, operators, selections and methods. Resolve a structural
     * entry with GetTarget before querying its semantic type.
     */
    bool IsTyped() const noexcept {
        switch (kind_) {
        case IrNodeKind::SYMBOL:
        case IrNodeKind::CONSTANT_UNION:
        case IrNodeKind::UNARY:
        case IrNodeKind::BINARY:
        case IrNodeKind::AGGREGATE:
        case IrNodeKind::SELECTION:
        case IrNodeKind::METHOD:           return true;
        case IrNodeKind::SWITCH:
        case IrNodeKind::LOOP:
        case IrNodeKind::BRANCH:
        case IrNodeKind::CHILD_OCCURRENCE: return false;
        }
        return false;
    }

    /**
     * @brief Returns the first syntax entry in this node's own child list.
     * @return Borrowed mutable first entry, or null. Resolve occurrence objects with GetTarget.
     */
    IrNode* GetChild() noexcept {
        return child_;
    }

    /**
     * @brief Returns the first syntax entry through a const graph.
     * @return Borrowed const first entry, or null.
     */
    const IrNode* GetChild() const noexcept {
        return child_;
    }

    /**
     * @brief Reads the final position without scanning the child list.
     * @return Borrowed last entry, or null when this node has no children.
     */
    const IrNode* GetLastChild() const noexcept {
        return last_child_;
    }

    /**
     * @brief Returns the following child of the same parent, or null.
     * @return Borrowed mutable next sibling, or null.
     */
    IrNode* GetSibling() noexcept {
        return sibling_;
    }

    /**
     * @brief Returns the following sibling through a const tree.
     * @return Borrowed immutable next sibling, or null.
     */
    const IrNode* GetSibling() const noexcept {
        return sibling_;
    }

    /**
     * @brief Returns the parent of this child-list position.
     * @return Borrowed parent of this entry, or null when the entry is detached.
     */
    const IrNode* GetParent() const noexcept {
        return parent_;
    }

    /**
     * @brief Returns the parent of this editable child-list position.
     * @return Mutable parent or null when this entry is detached.
     */
    IrNode* GetParent() noexcept {
        return parent_;
    }

    /**
     * @brief Checks whether the subtree may contain a reference to a shared syntax target.
     * @return Conservative flag which stays set after removal of a shared edge.
     */
    bool MayHaveSharedChildren() const noexcept {
        return may_have_shared_children_;
    }

    /**
     * @brief Returns this child's incoming role; detached nodes use SEQUENCE.
     * @return Semantic edge role, or SEQUENCE for a detached node.
     */
    IrChildRole GetRole() const noexcept {
        return role_;
    }

    /**
     * @brief Finds the first local child-list entry with the requested role.
     * @param role Incoming edge role; SEQUENCE finds the first aggregate element.
     * @return Borrowed entry or null when the optional role is absent. GetTarget resolves an entry.
     */
    IrNode* GetChild(IrChildRole role) noexcept {
        for (auto* node = child_; node != nullptr; node = node->sibling_) {
            if (node->role_ == role) {
                return node;
            }
        }
        return nullptr;
    }

    /**
     * @brief Finds a child-list entry through a const graph.
     * @param role Requested incoming edge role.
     * @return Borrowed const entry or null when absent.
     */
    const IrNode* GetChild(IrChildRole role) const noexcept {
        for (const auto* node = child_; node != nullptr; node = node->sibling_) {
            if (node->role_ == role) {
                return node;
            }
        }
        return nullptr;
    }

    /**
     * @brief Finds the semantic node for a named child role regardless of how it was attached.
     * @param role Incoming role to resolve. Use the entry list to enumerate a SEQUENCE.
     * @return Borrowed mutable target or null for an absent role or an empty sequence entry.
     */
    IrNode* GetChildTarget(IrChildRole role) noexcept {
        auto* entry = GetChild(role);
        return entry == nullptr ? nullptr : entry->GetTarget();
    }

    /**
     * @brief Resolves a named child through a const graph.
     * @param role Incoming role to resolve.
     * @return Borrowed const target or null for an absent role or an empty sequence entry.
     */
    const IrNode* GetChildTarget(IrChildRole role) const noexcept {
        const auto* entry = GetChild(role);
        return entry == nullptr ? nullptr : entry->GetTarget();
    }

    /**
     * @brief Attaches a detached syntax entry without transferring ownership.
     *
     * Aggregate children keep insertion order. Named roles follow upstream's default traversal
     * order even when attached out of order. Attaching an ordinary tree needs no scratch space.
     * Checking for cycles through shared descendants can allocate traversal scratch space.
     * @param child Stable semantic node or one occurrence object provided by the caller.
     * @param role Semantic edge role; only SEQUENCE may repeat.
     * @return False without mutation for an incompatible role or child type, a cycle, an attached
     * node or a duplicate singleton role.
     */
    [[nodiscard]] bool AppendChild(IrNode& child, IrChildRole role = IrChildRole::SEQUENCE) {
        const auto* target = child.GetTarget();
        if (child.parent_ != nullptr || child.sibling_ != nullptr || !AcceptsChild(target, role)) {
            return false;
        }
        for (auto* ancestor = this; ancestor != nullptr; ancestor = ancestor->parent_) {
            if (ancestor == target) {
                return false;
            }
        }
        IrNode** link = &child_;
        if (role == IrChildRole::SEQUENCE && last_child_ != nullptr) {
            link = &last_child_->sibling_;
        }
        while (*link != nullptr) {
            if (role != IrChildRole::SEQUENCE) {
                if ((*link)->role_ == role) {
                    return false;
                }
                if ((*link)->role_ > role) {
                    break;
                }
            }
            link = &(*link)->sibling_;
        }
        if (target != nullptr && target->may_have_shared_children_ && target->Reaches(*this)) {
            return false;
        }
        child.sibling_ = *link;
        *link          = &child;
        if (child.sibling_ == nullptr) {
            last_child_ = &child;
        }
        child.parent_ = this;
        child.role_   = role;
        if (target != nullptr && (target != &child || target->may_have_shared_children_)) {
            for (auto* ancestor = this; ancestor != nullptr && !ancestor->may_have_shared_children_;
                 ancestor       = ancestor->parent_) {
                ancestor->may_have_shared_children_ = true;
            }
        }
        return true;
    }

    /**
     * @brief Detaches one immediate child-list entry while preserving its target.
     * @param child Immediate entry to detach. Pass the occurrence itself for a shared entry.
     * @return True after unlinking, or false without mutation if it belongs elsewhere.
     */
    [[nodiscard]] bool RemoveChild(IrNode& child) noexcept {
        if (child.parent_ != this) {
            return false;
        }
        IrNode** link     = &child_;
        IrNode*  previous = nullptr;
        while (*link != &child) {
            previous = *link;
            link     = &(*link)->sibling_;
        }
        *link = child.sibling_;
        if (last_child_ == &child) {
            last_child_ = previous;
        }
        child.parent_  = nullptr;
        child.sibling_ = nullptr;
        child.role_    = IrChildRole::SEQUENCE;
        return true;
    }

    /**
     * @brief Replaces a child in place, preserving its list position and incoming role.
     * @param child Immediate entry, or the occurrence itself for a shared edge.
     * @param replacement Detached entry whose target is valid for the old role.
     * @return False without mutation if the new edge is invalid or would introduce a cycle.
     */
    [[nodiscard]] bool ReplaceChild(IrNode& child, IrNode& replacement) {
        const auto* target = replacement.GetTarget();
        if (child.parent_ != this || replacement.parent_ != nullptr ||
            replacement.sibling_ != nullptr || !AcceptsChild(target, child.role_)) {
            return false;
        }
        for (auto* ancestor = this; ancestor != nullptr; ancestor = ancestor->parent_) {
            if (ancestor == target) {
                return false;
            }
        }
        if (target != nullptr && target->may_have_shared_children_ && target->Reaches(*this)) {
            return false;
        }

        auto** link = &child_;
        while (*link != &child) {
            link = &(*link)->sibling_;
        }
        *link                = &replacement;
        replacement.sibling_ = child.sibling_;
        replacement.parent_  = this;
        replacement.role_    = child.role_;
        if (last_child_ == &child) {
            last_child_ = &replacement;
        }
        child.parent_  = nullptr;
        child.sibling_ = nullptr;
        child.role_    = IrChildRole::SEQUENCE;
        if (target != nullptr && (target != &replacement || target->may_have_shared_children_)) {
            for (auto* ancestor = this; ancestor != nullptr && !ancestor->may_have_shared_children_;
                 ancestor       = ancestor->parent_) {
                ancestor->may_have_shared_children_ = true;
            }
        }
        return true;
    }

    /**
     * @brief Detaches the entire suffix after an immediate child in one forward pass.
     * @param child Last entry to keep.
     * @return False if the entry belongs to a different parent.
     */
    [[nodiscard]] bool RemoveChildrenAfter(IrNode& child) noexcept {
        if (child.parent_ != this) {
            return false;
        }
        auto* next     = child.sibling_;
        child.sibling_ = nullptr;
        last_child_    = &child;
        while (next != nullptr) {
            auto* entry    = next;
            next           = entry->sibling_;
            entry->parent_ = nullptr;
            entry->sibling_ = nullptr;
            entry->role_    = IrChildRole::SEQUENCE;
        }
        return true;
    }

    /**
     * @brief Checks the object's concrete tag and downcasts without RTTI or resolving references.
     * @tparam T Concrete final node type exposing its KIND tag.
     * @return Typed node or null when tags differ.
     */
    template <typename T>
    T* As() noexcept {
        return kind_ == T::KIND ? static_cast<T*>(this) : nullptr;
    }

    /**
     * @brief Checks and downcasts a concrete node through a const tree.
     * @tparam T Concrete final node type exposing its KIND tag.
     * @return Const typed node or null when tags differ.
     */
    template <typename T>
    const T* As() const noexcept {
        return kind_ == T::KIND ? static_cast<const T*>(this) : nullptr;
    }

    /**
     * @brief Logical source coordinates retained independently of lexical byte offsets.
     */
    IrSourceLocation location_;

    /**
     * @brief Physical byte span in the parsed source when the node originates in syntax.
     */
    IrSourceSpan span_;

protected:

    /**
     * @brief Initializes a detached node with an immutable concrete tag.
     * @param kind Concrete family supplied by the derived constructor.
     */
    explicit IrNode(IrNodeKind kind) noexcept : kind_(kind) {
    }

    /**
     * @brief Leaves node and metadata storage reclamation to their concrete owners.
     */
    ~IrNode() = default;

private:

    friend class AstBundleTopology;

    /**
     * @brief Enforces the edge role and pointer target family of the upstream node declaration.
     * @param child Resolved semantic node, or null for a sequence slot with no value.
     * @param role Candidate incoming edge role.
     * @return True if the upstream declaration can represent this edge.
     */
    bool AcceptsChild(const IrNode* child, IrChildRole role) const noexcept {
        if (child == nullptr) {
            return kind_ == IrNodeKind::AGGREGATE && role == IrChildRole::SEQUENCE;
        }
        switch (kind_) {
        case IrNodeKind::SYMBOL:
        case IrNodeKind::CONSTANT_UNION:
        case IrNodeKind::CHILD_OCCURRENCE: return false;
        case IrNodeKind::UNARY:            return role == IrChildRole::OPERAND && child->IsTyped();
        case IrNodeKind::BINARY:
            return (role == IrChildRole::LEFT || role == IrChildRole::RIGHT) && child->IsTyped();
        case IrNodeKind::AGGREGATE: return role == IrChildRole::SEQUENCE;
        case IrNodeKind::SELECTION:
            return role == IrChildRole::TRUE_BLOCK || role == IrChildRole::FALSE_BLOCK ||
                   (role == IrChildRole::CONDITION && child->IsTyped());
        case IrNodeKind::SWITCH:
            return (role == IrChildRole::BODY && child->GetKind() == IrNodeKind::AGGREGATE) ||
                   (role == IrChildRole::CONDITION && child->IsTyped());
        case IrNodeKind::LOOP:
            return role == IrChildRole::BODY ||
                   ((role == IrChildRole::CONDITION || role == IrChildRole::TERMINAL) &&
                    child->IsTyped());
        case IrNodeKind::BRANCH: return role == IrChildRole::EXPRESSION && child->IsTyped();
        case IrNodeKind::METHOD: return role == IrChildRole::OBJECT && child->IsTyped();
        }
        return false;
    }

    /**
     * @brief Checks whether a semantic node is reachable through direct or shared child links.
     * @param destination Node whose reachability must be established before attaching an entry.
     * @return True if the destination is reachable, including from itself.
     */
    bool Reaches(const IrNode& destination) const {
        std::unordered_set<const IrNode*> visited{this};
        std::vector<const IrNode*>        pending{this};
        while (!pending.empty()) {
            const auto* node = pending.back();
            pending.pop_back();
            if (node == &destination) {
                return true;
            }
            for (const auto* entry = node->child_; entry != nullptr; entry = entry->sibling_) {
                const auto* target = entry->GetTarget();
                if (target != nullptr && visited.insert(target).second) {
                    pending.push_back(target);
                }
            }
        }
        return false;
    }

    /**
     * @brief Immutable tag used instead of virtual type queries.
     */
    const IrNodeKind kind_;

    /**
     * @brief First child shared by every concrete IR family.
     */
    IrNode* child_ = nullptr;

    /**
     * @brief Tail of the immediate child list, enabling constant-time sequence insertion.
     */
    IrNode* last_child_ = nullptr;

    /**
     * @brief Next child of parent_, or null at the end of its child list.
     */
    IrNode* sibling_ = nullptr;

    /**
     * @brief Parent of this particular position in a child list.
     */
    IrNode* parent_ = nullptr;

    /**
     * @brief Meaning of this node's incoming syntax edge.
     */
    IrChildRole role_ = IrChildRole::SEQUENCE;

    /**
     * @brief Conservatively records whether the direct subtree has ever contained a shared entry.
     */
    bool may_have_shared_children_ = false;
};

/**
 * @brief One position in a child list that borrows a semantic node or represents an empty slot.
 *
 * Sibling, role and parent belong to this position. Source location, children and semantic data
 * belong to the node returned by GetTarget. Each occurrence has a separate lifetime.
 *
 * @par IR example
 * If two parents share one folded value from `vec2(1.0, 2.0)`, a second edge can hold an
 * IrChildOccurrence that points to the existing IrConstantUnion. Following GetTarget from both
 * edges reaches the same constant. A null target represents an empty SEQUENCE position.
 */
class IrChildOccurrence final : public IrNode {
public:

    /**
     * @brief Tag for inspecting the structural entry without resolving its target.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::CHILD_OCCURRENCE;

    /**
     * @brief Creates a detached occurrence without duplicating its target.
     * @param target Borrowed semantic node or existing occurrence. Null creates an empty slot.
     */
    explicit IrChildOccurrence(IrNode* target = nullptr) noexcept
        : IrNode(KIND), target_(target == nullptr ? nullptr : target->GetTarget()) {
    }

private:

    friend class IrNode;

    /**
     * @brief Canonical semantic node, or null for an empty slot. Occurrences never chain.
     */
    IrNode* const target_;
};

inline IrNode* IrNode::GetTarget() noexcept {
    const auto* node = static_cast<const IrNode*>(this);
    return const_cast<IrNode*>(node->GetTarget());
}

inline const IrNode* IrNode::GetTarget() const noexcept {
    return kind_ == IrChildOccurrence::KIND ? static_cast<const IrChildOccurrence*>(this)->target_
                                            : this;
}

}  // namespace GLSL

#endif
