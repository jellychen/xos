/**
 * @file ir-arena.cc
 * @brief Allocate typed nodes and resolve ambiguous productions without extra node storage.
 */

#include "ir-arena.h"
#include "../compiler-strings.h"
#include "ir-factory.h"

#include <cstring>
#include <memory>
#include <stdexcept>

namespace XOS::TSCC {

/**
 * @brief Destroy each active dynamic type before releasing pooled bytes.
 */
Arena::~Arena() {
    for (auto* node : nodes_) {
        std::destroy_at(node);
    }
}

/**
 * @brief Register a stable node slot and construct the requested concrete type.
 * @param kind TypeScript syntax category.
 * @return Borrowed node valid until resolution or arena destruction.
 * @throws std::out_of_range For an invalid kind.
 */
Node* Arena::Make(Kind kind) {
    if (kind >= Kind::COUNT) {
        throw std::out_of_range(Strings::kInvalidKind);
    }

    /*
     * One slot size suffices because concrete classes use the base child list for storage.
     * Reserve the destruction entry before creating a live object.
     */
    void* storage = objects_.allocate(sizeof(Node), alignof(Node));
    nodes_.push_back(nullptr);
    auto* node    = Detail::ConstructNode(kind, storage, &objects_);
    node->slot_   = nodes_.size() - 1;
    nodes_.back() = node;
    return node;
}

/**
 * @brief Change the concrete type of an unpublished parser node in its existing slot.
 * @param node Sole reference to the detached parser root, replaced on success.
 * @param kind Final production selected by lookahead.
 * @throws std::logic_error On an invalid kind, published node or mismatched allocation domain.
 */
void Arena::Resolve(Node*& node, Kind kind) {
    if (!node || node->Parent() || node->children_.get_allocator().resource() != &objects_ ||
        kind >= Kind::COUNT) {
        throw std::logic_error(Strings::kPublishedNode);
    }

    if (node->kind_ == kind) {
        return;
    }

    /*
     * Preserve links outside the old object's lifetime. The factory constructs only
     * stateless subclasses and the empty child vector does not allocate.
     */
    Node saved(kind, &objects_);
    saved.CopySource(*node);
    saved.children_.swap(node->children_);

    /*
     * Rebind every pointer to the newly constructed dynamic type.
     */
    const auto slot    = node->slot_;
    void*      storage = dynamic_cast<void*>(node);
    std::destroy_at(node);
    node         = Detail::ConstructNode(kind, storage, &objects_);
    nodes_[slot] = node;
    node->slot_  = slot;
    node->CopySource(saved);
    node->children_.swap(saved.children_);
    for (auto* child : node->children_) {
        child->parent_ = node;
    }
}

/**
 * @brief Keep synthesized text alive across optimization passes.
 * @param text Temporary spelling.
 * @return Immutable view owned by this arena.
 */
std::string_view Arena::Save(std::string_view text) {
    if (text.empty()) {
        return {};
    }

    /*
     * Node text is length-delimited and never needs a trailing NUL.
     */
    auto* data = static_cast<char*>(objects_.allocate(text.size(), alignof(char)));
    std::memcpy(data, text.data(), text.size());
    return {data, text.size()};
}

}
