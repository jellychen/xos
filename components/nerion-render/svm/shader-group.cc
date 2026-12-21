/**
 * @file shader-group.cc
 * @brief Author live reusable graph definitions and validate their ownership boundaries.
 */

#include "../shader/shader-graph.h"
#include "world-cache.h"
#include "group-builder.h"

#include <stdexcept>
#include <unordered_set>

namespace XOS::Nerion {

/**
 * @brief Create the optional interface on first use.
 * @return State owned by this editor.
 */
Detail::GroupState& ShaderGraph::Groups() {
    if (!groups_) {
        groups_ = std::make_shared<Detail::GroupState>();
    }
    return *groups_;
}

/**
 * @brief Create a socket placeholder in the regular node pool.
 * @param name Stable group input identifier.
 * @param socket Typed output of the local placeholder.
 * @param value Numeric default or null for an incoming shader.
 * @return Expression local to the definition.
 * @throws std::invalid_argument For a duplicate name or incompatible default.
 */
ShaderLink
ShaderGraph::Declare(std::string_view name, std::string_view socket, const ShaderValue* value) {
    auto& inputs = Groups().inputs_;
    if (name.empty() || inputs.contains(name)) {
        throw std::invalid_argument("A group input needs a unique nonempty name");
    }
    const auto id = Allocate("groupInput");
    try {
        ShaderLink link{id, std::string{socket}};
        if (value) {
            /*
             * Seed the declared domain before validating the value through
             * the same finite-value checks as ordinary constant nodes.
             */
            nodes_.at(id).outputs_.emplace(link.second, *value);
            SetOutput(id, socket, *value);
        }
        inputs.emplace(name, link);
        return link;
    } catch (...) {
        nodes_.erase(id);
        throw;
    }
}

/**
 * @brief Declare a named numeric input with a typed default.
 * @param name Unique input identifier in this definition.
 * @param value Initial scalar, color or vector.
 * @return Local expression reading the instance's current binding.
 * @throws std::invalid_argument For an invalid name, type or nonfinite default.
 */
ShaderLink ShaderGraph::Parameter(std::string_view name, const ShaderValue& value) {
    if (std::holds_alternative<float>(value)) {
        return Declare(name, "value", &value);
    }
    if (std::holds_alternative<Color>(value)) {
        return Declare(name, "color", &value);
    }
    if (std::holds_alternative<glm::vec3>(value)) {
        return Declare(name, "vector", &value);
    }
    throw std::invalid_argument("Expected a float, Color or glm::vec3 group parameter");
}

/**
 * @brief Declare a shader input for compositions such as a reusable coat.
 * @param name Unique input identifier.
 * @return Local closure handle.
 * @throws std::invalid_argument For an empty or duplicate name.
 */
ShaderNodeId ShaderGraph::SurfaceInput(std::string_view name) {
    return Declare(name, "surface", nullptr).first;
}

/**
 * @brief Select a group result by its public identifier.
 * @param name Output name or the standard surface socket.
 * @return A link in this definition, valid until the next edit.
 * @throws std::invalid_argument For missing results.
 */
const ShaderLink& ShaderGraph::Export(std::string_view name) const {
    if (name == "surface") {
        const auto& links = Get(output_).links_;
        if (const auto it = links.find(name); it != links.end()) {
            return it->second;
        }
    } else if (groups_) {
        if (const auto it = groups_->outputs_.find(name); it != groups_->outputs_.end()) {
            return it->second;
        }
    }
    throw std::invalid_argument("Unknown group result " + std::string{name});
}

/**
 * @brief Add a public output or redirect it without changing its domain.
 * @param name Stable result name.
 * @param source Local source expression.
 * @throws std::invalid_argument For an empty name, a disabled output or domain change.
 * @throws std::out_of_range For a removed or foreign producer.
 */
void ShaderGraph::Expose(std::string_view name, const ShaderLink& source) {
    if (name.empty()) {
        throw std::invalid_argument("A group output needs a name");
    }
    if (name == "surface") {
        Connect(source, output_, name);
        return;
    }
    const auto link    = Output(source, source.second);
    auto&      outputs = Groups().outputs_;
    if (const auto it = outputs.find(name); it != outputs.end()) {
        const auto& old = it->second;
        if (old == link) {
            return;
        }
        if (SocketType(Get(old.first), true, old.second) !=
            SocketType(Get(link.first), true, link.second)) {
            throw std::invalid_argument("Cannot change the type of a group output");
        }
    }
    outputs.insert_or_assign(std::string{name}, link);
    ++revision_;
}

/**
 * @brief Borrow the definition retained by an instance.
 * @param node Live group handle.
 * @return Referenced graph, valid until reassignment or removal.
 * @throws std::invalid_argument For a group awaiting assignment.
 */
const ShaderGraph& ShaderGraph::Definition(ShaderNodeId node) const {
    if (groups_) {
        if (const auto it = groups_->instances_.find(node); it != groups_->instances_.end()) {
            return *it->second;
        }
    }
    throw std::invalid_argument("A group needs a definition");
}

/**
 * @brief Create a group and apply its overrides as one edit.
 * @param definition Live editor retained by the instance.
 * @param bindings Unique instance inputs as defaults or graph-local links.
 * @return Instance handle owned by this graph.
 * @throws std::invalid_argument For an invalid definition, cycle or socket.
 * @throws std::out_of_range For foreign or removed input producers.
 */
ShaderNodeId ShaderGraph::Group(
    std::shared_ptr<const ShaderGraph>   definition,
    std::initializer_list<ShaderBinding> bindings) {
    const auto id = Add(NodeKind::GROUP);
    try {
        SetGroup(id, std::move(definition));
        const auto& node = Get(id);
        for (const auto& [name, binding] : bindings) {
            if (node.inputs_.contains(name) || node.links_.contains(name)) {
                throw std::invalid_argument("Duplicate group input " + std::string{name});
            }
            if (const auto* link = std::get_if<ShaderLink>(&binding)) {
                Connect(*link, id, name);
            } else {
                Set(id, name, std::get<ShaderValue>(binding));
            }
        }
    } catch (...) {
        Remove(id);
        throw;
    }
    return id;
}

/**
 * @brief Verify graph ownership and preserve the types of all installed wires.
 * @param node Group to edit.
 * @param definition New definition retained after successful validation.
 * @throws std::invalid_argument For incompatible interfaces or recursive ownership.
 * @throws std::out_of_range For an invalid local handle.
 */
void ShaderGraph::SetGroup(ShaderNodeId node, std::shared_ptr<const ShaderGraph> definition) {
    auto& call = nodes_.at(node);
    if (call.type_ != "group" || !definition) {
        throw std::invalid_argument("Expected a group node and a definition");
    }
    auto& instances = Groups().instances_;
    if (instances.contains(node) && instances.at(node) == definition) {
        return;
    }
    /*
     * All authored references own their definitions, including unused branches.
     * Check the ownership DAG before retaining anything, independent of wiring.
     */
    std::unordered_set<const ShaderGraph*> visited;
    std::vector<const ShaderGraph*>        pending{definition.get()};
    while (!pending.empty()) {
        const auto* next = pending.back();
        pending.pop_back();
        if (next == this) {
            throw std::invalid_argument("Recursive shader group");
        }
        if (next->groups_ && visited.insert(next).second) {
            for (const auto& item : next->groups_->instances_) {
                pending.push_back(item.second.get());
            }
        }
    }

    /*
     * A replacement may add sockets. Bindings already in use must survive,
     * including defaults temporarily hidden behind incoming links.
     */
    const auto input = [&](const std::string& key) {
        if (!definition->groups_ || !definition->groups_->inputs_.contains(key)) {
            throw std::invalid_argument("Missing group input " + key);
        }
        const auto& link = definition->groups_->inputs_.at(key);
        const auto  type = definition->SocketType(definition->Get(link.first), true, link.second);
        if (type != SocketType(call, false, key)) {
            throw std::invalid_argument("Incompatible group input " + key);
        }
    };
    for (const auto& item : call.inputs_) {
        input(item.first);
    }
    for (const auto& item : call.links_) {
        input(item.first);
    }
    const auto output = [&](const ShaderLink& source) {
        if (source.first == node) {
            const auto& link = definition->Export(source.second);
            if (definition->SocketType(definition->Get(link.first), true, link.second) !=
                SocketType(call, true, source.second)) {
                throw std::invalid_argument("Incompatible group output " + source.second);
            }
        }
    };
    if (call.consumers_) {
        for (const auto& item : nodes_) {
            for (const auto& edge : item.second.links_) {
                output(edge.second);
            }
        }
    }
    for (const auto& item : groups_->outputs_) {
        output(item.second);
    }
    instances.insert_or_assign(node, std::move(definition));
    call.revision_ = ++revision_;
    InvalidateSurface(call);
}

/**
 * @brief Translate child edits onto the parent clock for affected material instances only.
 * @param world Check the active background instead of the surface.
 */
void ShaderGraph::RefreshGroups(bool world) const {
    if (!groups_) {
        return;
    }
    const auto& previous = world ? groups_->world_ : groups_->surface_;
    if (!previous) {
        return;
    }
    for (const auto& [index, nested] : previous->children_) {
        const auto instance = previous->nodes_.at(index).id_;
        if (Detail::GroupBuilder::Current(*this, instance, *nested)) {
            continue;
        }
        if (world) {
            if (world_) {
                world_->fields_ = {};
            }
            return;
        }
        /*
         * Keep checking the last successful snapshot until the next one
         * succeeds. If this compilation fails, further changes to sibling
         * definitions must still invalidate their own cached textures.
         */
        if (groups_->instances_.contains(instance)) {
            groups_->epochs_[instance] = ++revision_;
        }
        compiled_.reset();
    }
}

}  // namespace XOS::Nerion
