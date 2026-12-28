/**
 * @file shader-node.h
 * @brief Pooled node data and typed editable values for material graphs.
 */

#ifndef NXR_NERION_RENDER_SHADER_SHADER_NODE_H
#define NXR_NERION_RENDER_SHADER_SHADER_NODE_H

#include "curve-mapping.h"
#include "ramp-stop.h"
#include "../core/color.h"
#include "../scene/texture.h"

#include <glm/vec3.hpp>
#include <glm/vec2.hpp>

#include <array>

#include <cstdint>
#include <map>
#include <memory>
#include <memory_resource>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace XOS::Nerion {

class IesProfile;

namespace Detail {
class GroupBuilder;
struct PreethamSky;
}

/**
 * @brief Opaque identity independent of pool addresses. Zero is reserved for an absent node.
 */
using ShaderNodeId = std::uint64_t;

/**
 * @brief Source socket identified by node handle and stable socket identifier.
 */
using ShaderLink = std::pair<ShaderNodeId, std::string>;

/**
 * @brief Socket defaults and operator properties. RGB values are scene-linear.
 */
using ShaderValue = std::variant<float, Color, glm::vec3, int, bool, std::string>;

/**
 * @brief Share a pool across graphs edited serially on one thread. Graphs retain the pool.
 * @details Released nodes and map buckets are recycled until the last owner releases the pool.
 */
class ShaderNodePool final {
    friend class ShaderGraph;

    /**
     * @brief Only graphs can allocate and release nodes, keeping live references valid.
     */
    std::pmr::unsynchronized_pool_resource storage_;
};

/**
 * @brief Inspect a node through ShaderGraph::Get. Edits pass through graph validation.
 */
struct ShaderNode {
    /**
     * @brief Stable producer identity and graph-local edit number.
     * @details Frozen nodes retain the latest edit anywhere in their dependency chain.
     */
    ShaderNodeId  id_{};
    std::uint64_t revision_{};

    /**
     * @brief A producer can yield signed color or radiance above one.
     */
    bool extended_range_{};

    /**
     * @brief Whether any producer depends on spatial coordinates.
     */
    bool spatial_{};

    /**
     * @brief A forward color table is required along at least one dependency path.
     */
    bool filtered_{};

    /**
     * @brief Whether a visible output needs the full RGB signal.
     */
    bool needs_color_{};

    /**
     * @brief Canonical operator name from the graph catalog.
     */
    std::string type_;

    /**
     * @brief Authored socket overrides and node properties. Unset values keep node defaults.
     */
    std::map<std::string, ShaderValue, std::less<>> inputs_, outputs_, properties_;

    /**
     * @brief One upstream output per connected input. Outputs can feed any number of inputs.
     */
    std::map<std::string, ShaderLink, std::less<>> links_;

    /**
     * @brief Optional immutable image for texture nodes, shared by material snapshots.
     */
    std::shared_ptr<const Texture> image_;

    /**
     * @brief Immutable measured photometry retained by IES Texture nodes.
     */
    std::shared_ptr<const IesProfile> ies_;

    /**
     * @brief Daylight coefficients shared by both integrators in a frozen program.
     */
    std::shared_ptr<const Detail::PreethamSky> sky_;

    /**
     * @brief Optional sorted stops shared across immutable graph revisions.
     */
    std::shared_ptr<const std::vector<RampStop>> ramp_;

    /**
     * @brief Controls and compiled lookup shared only by the curve nodes that need them.
     */
    using Curves = CurveMapping;
    std::shared_ptr<const Curves> curves_;

    /**
     * @brief Number of live outgoing links. Zero makes appending a consumer constant time.
     */
    std::size_t consumers_{};

private:

    friend class ShaderGraph;
    friend class Detail::GroupBuilder;

    /**
     * @brief Last surface publication that used this pool entry.
     * @details Only the editor stamps live entries. A preview or world freeze leaves it alone.
     */
    mutable std::uint64_t publication_{};
};

}

#endif
