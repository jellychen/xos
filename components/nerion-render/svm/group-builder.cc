/**
 * @file group-builder.cc
 * @brief Project live group outputs and lower their inputs into the ordinary material graph.
 */

#include "group-builder.h"
#include "../shader/shader-graph.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Validate one active instance without visiting unchanged producers.
 * @param graph Editor containing the instance.
 * @param instance Local handle of the frozen call.
 * @param tree Hierarchy captured for this call on the last successful publication.
 * @return Whether the contributing definition and all its live children are unchanged.
 */
bool GroupBuilder::Current(const ShaderGraph& graph, ShaderNodeId instance, const GroupTree& tree) {
    if (!graph.groups_ || !graph.groups_->instances_.contains(instance)) {
        return false;
    }
    const auto& child = graph.Definition(instance);
    if (tree.owner_ != child.output_) {
        return false;
    }
    /*
     * If an editor changed, compare only the nodes used by this invocation.
     * An edit to a separate output of the same definition can be ignored.
     */
    if (tree.revision_ != child.revision_) {
        for (const auto& node : tree.nodes_) {
            const auto entry = child.nodes_.find(node.id_);
            if (entry == child.nodes_.end() || entry->second.revision_ != node.revision_) {
                return false;
            }
        }
        for (const auto& [name, target] : tree.outputs_) {
            const auto& exports =
                name == "surface" ? child.Get(child.output_).links_ : child.groups_->outputs_;
            const auto found = exports.find(name);
            if (found == exports.end() || found->second.first != tree.nodes_.at(target.first).id_ ||
                found->second.second != target.second) {
                return false;
            }
        }
    }
    for (const auto& [index, nested] : tree.children_) {
        if (!Current(child, tree.nodes_.at(index).id_, *nested)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Capture just the outputs used by consumers of one invocation.
 * @param graph Local graph containing the selected producers.
 * @param roots External result names mapped to local expressions.
 * @param publish Stamp contributing nodes in the root material editor.
 * @return Frozen hierarchy containing only contributing sockets and nodes.
 * @throws std::invalid_argument For a missing result or invalid instance input.
 */
std::shared_ptr<GroupTree>
GroupBuilder::Capture(const ShaderGraph& graph, const Links& roots, bool publish) {
    auto tree       = std::make_shared<GroupTree>();
    tree->revision_ = graph.revision_;
    tree->owner_    = graph.output_;

    /*
     * Collect all requested outputs before splitting an instance. Shared
     * producers appear once even when two result sockets feed one consumer.
     */
    std::vector<ShaderNodeId> endpoints;
    endpoints.reserve(roots.size());
    std::unordered_map<ShaderNodeId, std::set<std::string, std::less<>>> requested;
    for (const auto& [name, link] : roots) {
        requested[link.first].insert(link.second);
        if (!name.empty()) {
            tree->domains_[name] = graph.SocketType(graph.Get(link.first), true, link.second);
        }
        endpoints.push_back(link.first);
    }
    const auto order = graph.Dependencies(endpoints, true);
    /*
     * Visit consumers before producers to prune unused arguments. Retain the
     * order separately so the frozen links can later use dense local indices.
     */
    std::unordered_map<ShaderNodeId, std::shared_ptr<GroupTree>> children;
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        const auto selected = requested.find(*it);
        if (selected == requested.end()) {
            continue;
        }
        const auto& source = graph.Get(*it);
        if (publish) {
            source.publication_ = graph.publication_;
        }
        auto& node = tree->nodes_.emplace_back(ShaderGraph::Snapshot(source));
        if (node.type_ == "group") {
            if (publish) {
                const auto epoch = state_->epochs_.find(node.id_);
                if (epoch != state_->epochs_.end()) {
                    node.revision_ = std::max(node.revision_, epoch->second);
                }
            }
            const auto& child = graph.Definition(node.id_);
            Links       outputs;
            for (const auto& name : selected->second) {
                outputs.emplace(name, child.Export(name));
            }
            auto       nested = Capture(child, outputs, false);
            const auto unused = [&](const auto& binding) {
                return !nested->inputs_.contains(binding.first);
            };
            std::erase_if(node.links_, unused);
            std::erase_if(node.inputs_, unused);
            /*
             * An editor can remove and redeclare an input between publications.
             * Old overrides are valid only for the original domain, even when
             * an incoming wire currently masks the stored default.
             */
            for (const auto& [name, value] : node.inputs_) {
                const auto& parameter = nested->inputs_.at(name);
                const auto& defaults  = nested->nodes_.at(parameter.first).outputs_;
                if (!defaults.contains(parameter.second) ||
                    defaults.at(parameter.second).index() != value.index()) {
                    throw std::invalid_argument("Incompatible group override " + name);
                }
            }
            children.emplace(node.id_, std::move(nested));
        }
        for (const auto& socket : selected->second) {
            if (!socket.empty()) {
                (void)graph.Output(node.id_, socket);
            }
        }
        for (const auto& [name, link] : node.links_) {
            const auto& producer = graph.Get(link.first);
            if (node.type_ == "group" || producer.type_ == "group") {
                const auto from = graph.SocketType(producer, true, link.second);
                const auto to   = graph.SocketType(node, false, name);
                if (ShaderGraph::RequireConnection(from, to, node.type_) && node.type_ == "group") {
                    children.at(node.id_)->conversions_.insert(name);
                }
            }
            requested[link.first].insert(link.second);
        }
    }

    /*
     * Rewrite the hierarchy in producer order while preserving original
     * handles for cache validation. Only group-local indices cross the wire.
     */
    std::reverse(tree->nodes_.begin(), tree->nodes_.end());
    std::unordered_map<ShaderNodeId, std::size_t> offsets;
    offsets.reserve(tree->nodes_.size());
    for (auto& node : tree->nodes_) {
        const auto index = offsets.size();
        offsets.emplace(node.id_, index);
        for (auto& item : node.links_) {
            item.second.first = offsets.at(item.second.first);
        }
        if (node.type_ == "group") {
            tree->children_.emplace(index, std::move(children.at(node.id_)));
        }
    }
    if (graph.groups_) {
        for (const auto& [key, input] : graph.groups_->inputs_) {
            if (offsets.contains(input.first)) {
                tree->inputs_.emplace(key, ShaderLink{offsets.at(input.first), input.second});
            }
        }
    }
    for (const auto& [key, link] : roots) {
        tree->outputs_.emplace(key, ShaderLink{offsets.at(link.first), link.second});
    }
    return tree;
}

namespace {

/**
 * @brief Materialize a typed default or an explicit boundary conversion.
 * @param node Local input placeholder to replace with a normal expression.
 * @param socket Placeholder output domain.
 * @param value Instance override, otherwise use the declaration default.
 * @param link Optional upstream expression requiring numeric conversion.
 */
void BindParameter(
    ShaderNode&        node,
    const std::string& socket,
    const ShaderValue* value,
    const ShaderLink*  link) {
    if (link) {
        /*
         * Preserve the declared domain when a signal is forwarded through
         * a differently typed group socket and converted again downstream.
         */
        node.outputs_.clear();
        if (socket == "value") {
            node.type_                    = "math";
            node.properties_["operation"] = std::string{"MULTIPLY"};
            node.links_["value"]          = *link;
            node.inputs_["b"]             = 1.f;
        } else if (socket == "vector") {
            node.type_                    = "vectorMath";
            node.properties_["operation"] = std::string{"SCALE"};
            node.links_["vector"]         = *link;
            node.inputs_["scale"]         = 1.f;
        } else {
            node.type_             = "mixColor";
            node.links_["colorA"]  = *link;
            node.inputs_["factor"] = 0.f;
        }
        return;
    }
    if (socket == "surface") {
        node.type_            = "emission";
        node.inputs_["color"] = Color{0, 0, 0};
        return;
    }
    if (value) {
        node.outputs_.at(socket) = *value;
    }
    if (socket == "vector") {
        const auto v = std::get<glm::vec3>(node.outputs_.at(socket));
        node.type_   = "combine";
        node.inputs_ = {
            {"x", v.x},
            {"y", v.y},
            {"z", v.z}
        };
        node.outputs_.clear();
    } else {
        node.type_ = socket == "color" ? "color" : "number";
    }
}

}  // namespace

/**
 * @brief Emit ordinary SVM producers once per occurrence in the instance tree.
 * @param tree Group-local hierarchy captured on the authoring thread.
 * @param call Invoking node with already resolved edges, or null at the material root.
 * @param output Flat program receiving producers before consumers.
 * @return Resolved global sockets for this scope.
 * @throws std::invalid_argument For invalid bindings or an incomplete interface.
 */
GroupBuilder::Links
GroupBuilder::Expand(const GroupTree& tree, const ShaderNode* call, CompiledGraph& output) {
    /*
     * An alias can refer to any output of any ancestor, including a forwarded
     * group input. Ordinary nodes preserve their output names unchanged.
     */
    std::vector<std::size_t>                                         local(tree.nodes_.size());
    std::unordered_map<std::size_t, std::pair<Links, std::uint64_t>> aliases;
    std::unordered_map<std::size_t, const Links::value_type*>        parameters;
    for (const auto& item : tree.inputs_) {
        parameters.emplace(item.second.first, &item);
    }
    const auto resolve = [&](const ShaderLink& source,
                             std::uint64_t*    revision = nullptr) -> ShaderLink {
        if (const auto found = aliases.find(source.first); found != aliases.end()) {
            if (revision) {
                *revision = std::max(*revision, found->second.second);
            }
            return found->second.first.at(source.second);
        }
        return {local.at(source.first), source.second};
    };
    for (std::size_t index = 0; index < tree.nodes_.size(); ++index) {
        auto node = tree.nodes_[index];
        if (call) {
            /*
             * Two instances of the same producer may bake different textures.
             * Give each instance path a stable identity in the outer editor.
             */
            const auto key      = std::pair{call->id_, node.id_};
            const auto previous = state_->identities_.find(key);
            node.id_ =
                previous == state_->identities_.end() ? ShaderGraph::NextId() : previous->second;
            live_.emplace(key, node.id_);
            node.revision_ = call->revision_;
        }
        if (node.type_ == "groupInput") {
            const auto& [name, input] = *parameters.at(index);
            const auto& socket        = input.second;
            if (call && call->links_.contains(name)) {
                const auto& source = call->links_.at(name);
                if (!tree.conversions_.contains(name)) {
                    aliases[index].first.emplace(socket, source);
                    continue;
                }
                BindParameter(node, socket, nullptr, &source);
            } else {
                const auto* value =
                    call && call->inputs_.contains(name) ? &call->inputs_.at(name) : nullptr;
                BindParameter(node, socket, value, nullptr);
            }
        } else {
            for (auto& item : node.links_) {
                auto& link = item.second;
                /*
                 * Forward the last interface edit even through a chain of
                 * aliases that do not generate instructions of their own.
                 */
                link = resolve(link, &node.revision_);
            }
        }
        if (node.type_ == "group") {
            aliases.try_emplace(
                index, Expand(*tree.children_.at(index), &node, output), node.revision_);
        } else {
            local[index] = output.nodes_.size();
            output.nodes_.push_back(std::move(node));
        }
    }
    Links results;
    for (const auto& [key, link] : tree.outputs_) {
        results.emplace(key, resolve(link));
    }
    return results;
}

/**
 * @brief Bind requested group outputs before ordinary material lowering.
 * @param graph Root editor.
 * @param root Material, world or preview expression.
 * @param program Flat program with optional authored hierarchy.
 * @throws std::invalid_argument If a required interface is unavailable.
 */
void GroupBuilder::Build(const ShaderGraph& graph, const ShaderLink& root, CompiledGraph& program) {
    state_             = graph.groups_.get();
    const bool publish = root.first == graph.output_;
    auto       source  = Capture(
        graph,
        {
            {"", root}
    },
        publish);
    program.nodes_.reserve(source->nodes_.size());
    program.terminal_ = Expand(*source, nullptr, program).at("");
    if (publish) {
        state_->identities_ = std::move(live_);
    }
    if (!source->children_.empty()) {
        program.source_ = std::move(source);
    }
}

}  // namespace XOS::Nerion::Detail
