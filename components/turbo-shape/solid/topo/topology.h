/**
 * @file topology.h
 * @brief Numbers topology independently of storage order and preserves every edge use.
 * @details C++20 adaptation of SolidCraft kernel-api topology. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_TOPOLOGY_H
#define TS_SOLID_TOPO_TOPOLOGY_H

#include "held-topology.h"
#include "topology-order.h"

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Reason a topology cannot be numbered, in validation order.
 */
enum class TopologyError {
    /**
     * @brief All references resolved.
     */
    SUCCESS,
    /**
     * @brief A native face identifier is listed twice.
     */
    DUPLICATE_FACE,
    /**
     * @brief A native edge identifier is listed twice.
     */
    DUPLICATE_EDGE,
    /**
     * @brief A shell refers to an unknown face.
     */
    MISSING_FACE,
    /**
     * @brief A listed face occurs in no shell.
     */
    UNUSED_FACE,
    /**
     * @brief A loop or wire refers to an unknown edge.
     */
    MISSING_EDGE,
    /**
     * @brief A listed edge occurs in no loop or wire.
     */
    UNUSED_EDGE,
    /**
     * @brief An entity count or loop position exceeds the index type.
     */
    INDEX_LIMIT
};

/**
 * @brief Immutable canonical topology and native handle correspondence.
 * @details Numbering checks references. Geometric validity and manifold checks remain separate.
 */
class Topology {
public:

    using Index  = std::uint32_t;
    using Loop   = TopologyLoop<Index>;
    using Shell  = TopologyShell<Index>;
    using Region = TopologyRegion<Index>;

    /**
     * @brief Walks oriented shells, then edges and vertices in first-encounter order.
     * @param input Topology with arbitrary unsigned native identifiers.
     * @param error Optional first failure, reset on success.
     * @return Complete numbering or no result for invalid references or index overflow.
     */
    [[nodiscard]] static std::optional<Topology> Canonical(
        const HeldTopology& input,
        TopologyError*      error = nullptr);

    /**
     * @brief Extracts groups of material regions with their cavities and selected islands.
     * @param groups Material ordinals excluding region zero and voids, in requested order.
     * @return One record per group or no value if any group is invalid. Face, edge and vertex
     * Ids() in each result refer to canonical indices in this record.
     */
    [[nodiscard]] std::optional<std::vector<Topology>> Parts(
        std::span<const std::vector<std::size_t>> groups) const;

    /**
     * @brief Separates exterior shells while keeping all nested regions together.
     * @return Records in exterior shell order or no value for inconsistent incidence.
     * Entity Ids() refer to canonical indices in this record.
     */
    [[nodiscard]] std::optional<std::vector<Topology>> SeparateBodies() const;

    /**
     * @brief Checks region membership, shell closure, wire references and oriented loop chains.
     * @return True for a structurally valid boundary record. Geometry and manifoldness are
     * checked separately when building editable bodies.
     */
    [[nodiscard]] bool CheckStructure() const;

    /**
     * @brief Accesses native and canonical face identifiers.
     * @return Borrowed face numbering.
     */
    [[nodiscard]] const TopologyOrder& Faces() const noexcept {
        return faces_;
    }

    /**
     * @brief Accesses native and canonical edge identifiers.
     * @return Borrowed edge numbering.
     */
    [[nodiscard]] const TopologyOrder& Edges() const noexcept {
        return edges_;
    }

    /**
     * @brief Accesses native and canonical vertex identifiers.
     * @return Borrowed vertex numbering.
     */
    [[nodiscard]] const TopologyOrder& Vertices() const noexcept {
        return vertices_;
    }

    /**
     * @brief Lists all distinct shells in first-encounter order.
     * @return Borrowed shell members.
     */
    [[nodiscard]] std::span<const Shell> Shells() const noexcept {
        return shells_;
    }

    /**
     * @brief Lists regions including the exterior.
     * @return Borrowed regions in input order.
     */
    [[nodiscard]] std::span<const Region> Regions() const noexcept {
        return regions_;
    }

    /**
     * @brief Counts bounded nonvoid regions.
     * @return Number of material regions.
     */
    [[nodiscard]] std::size_t MaterialRegions() const noexcept {
        return material_;
    }

    /**
     * @brief Counts distinct face shells.
     * @return Shell count excluding wires and isolated vertices.
     */
    [[nodiscard]] std::size_t FaceShells() const noexcept {
        return face_shells_;
    }

    /**
     * @brief Finds face shells that are not outer shells of bounded regions.
     * @return Canonical shell indices in increasing order.
     */
    [[nodiscard]] std::vector<Index> OpenFaceShells() const;

    /**
     * @brief Tests the single-shell sheet predicate with loop uses counted per face side.
     * @return True for one oriented shell with only lamina and manifold edges.
     */
    [[nodiscard]] bool IsSheet() const noexcept;

    /**
     * @brief Counts edge positions and one place per vertex loop.
     * @return Total number of loop positions.
     */
    [[nodiscard]] std::size_t LoopPlaces() const noexcept {
        return places_;
    }

    /**
     * @brief Reads a face in stored loop order.
     * @param face Canonical face index.
     * @return Borrowed loops or no value past the face table.
     */
    [[nodiscard]] std::optional<std::span<const Loop>> FaceLoops(std::size_t face) const noexcept;

    /**
     * @brief Enumerates each edge once in stored loop order.
     * @param face Canonical face index.
     * @return Edge indices or no value for an invalid face.
     */
    [[nodiscard]] std::optional<std::vector<Index>> FaceEdges(std::size_t face) const;

    /**
     * @brief Lists distinct faces sharing any edge.
     * @param face Canonical face index.
     * @return Neighbouring faces in ascending order, empty for a missing face.
     */
    [[nodiscard]] std::vector<Index> FaceNeighbours(std::size_t face) const;

    /**
     * @brief Reads the original direction of a numbered edge.
     * @param edge Canonical edge index.
     * @return Start and end vertices or no value for an invalid index.
     */
    [[nodiscard]] std::optional<std::array<Index, 2>> EdgeVertices(std::size_t edge) const noexcept;

    /**
     * @brief Reads edge uses with the first traversal occurrence primary and retained radial order.
     * @param edge Canonical edge index.
     * @return Borrowed face, loop and stored position triples, absent past the edge table.
     */
    [[nodiscard]] std::optional<std::span<const glm::uvec3>> EdgeUses(
        std::size_t edge) const noexcept;

    /**
     * @brief Reads both uses, including the two sides of a seam.
     * @param edge Canonical edge index.
     * @return A face pair only when the edge has exactly two uses.
     */
    [[nodiscard]] std::optional<std::array<Index, 2>> EdgeFacePair(std::size_t edge) const noexcept;

    /**
     * @brief Collects each incident face once.
     * @param edge Canonical edge index.
     * @return Unique faces in use order, empty for wires or missing edges.
     */
    [[nodiscard]] std::vector<Index> EdgeFaces(std::size_t edge) const;

private:

    friend class HeldSheet;

    /**
     * @brief Renumbers a selected region list and rotates retained radial cycles.
     * @param regions Destination region order with source shell references.
     * @return Structurally checked record with source indices or no value for invalid membership.
     */
    [[nodiscard]] std::optional<Topology> Renumber(std::vector<Region> regions) const;

    /**
     * @brief Populates all tables in an unpublished instance.
     * @param input Native topology.
     * @return First numbering failure or success.
     */
    [[nodiscard]] TopologyError Build(const HeldTopology& input);

    /**
     * @brief Stores each shell once and references it from its owning regions.
     * @param input Topology with resolved face, edge and vertex ids.
     * @return False if a new shell index exceeds the index type.
     */
    [[nodiscard]] bool BuildShells(const HeldTopology& input);

    /**
     * @brief Native identifier tables.
     */
    TopologyOrder faces_, edges_, vertices_;

    /**
     * @brief Unique shells and ordered region membership.
     */
    std::vector<Shell>  shells_;
    std::vector<Region> regions_;

    /**
     * @brief Face loops and edge uses indexed by prefix offsets.
     */
    std::vector<std::size_t>          loop_offsets_, use_offsets_;
    std::vector<Loop>                 loops_;
    std::vector<glm::uvec3>           uses_;
    std::vector<std::array<Index, 2>> endpoints_;

    /**
     * @brief Cached region, shell and loop counts.
     */
    std::size_t material_ = 0, face_shells_ = 0, places_ = 0;
};

}

#endif
