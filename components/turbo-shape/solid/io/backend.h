/**
 * @file backend.h
 * @brief Exchanges checked native records and exact shells through one backend.
 * @details C++20 adaptation of SolidCraft backend exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_BACKEND_H
#define TS_SOLID_IO_BACKEND_H

#include "base/io/mesh/data.h"
#include "solid/held/held-body.h"
#include "solid/split/split-record.h"

#include <memory>
#include <optional>
#include <string_view>
#include <variant>

namespace XOS::TS::Solid {

/**
 * @brief Reports the availability of one operation family for dispatch.
 */
enum class BackendSupport {
    /**
     * @brief No native solid operation is available for this name.
     */
    NO,
    /**
     * @brief The local kernel accepts a subset of the operation family.
     */
    SOME,
    /**
     * @brief The named operation is available for its supported primitive domain.
     */
    YES
};

/**
 * @brief Owns an exported record or shell and its optional verified split provenance.
 * @tparam T Detached BodyRecord or Boundary.
 */
template <class T>
struct BackendExport {
    /**
     * @brief Geometry in the native snapshot's dense local order.
     */
    T geometry_;

    /**
     * @brief Shared split provenance, absent when the producer supplied no such operation.
     */
    std::shared_ptr<const SplitRecord> history_;
};

/**
 * @brief Routes exact single-shell geometry across the retained body boundary.
 * @details Records preserve vertex tolerances. Exact exchange accepts native Boundary incidence and
 * does not fit absent trim curves.
 */
class Backend {
public:

    /**
     * @brief The exchange boundary distinguishes discrete meshes from checked solid handles.
     */
    using Form = std::variant<HeldBody, std::shared_ptr<const Base::MeshData>>;

    /**
     * @brief Identifies the local adapter and its SolidCraft API baseline.
     * @return A static string distinct from the upstream engine identity.
     */
    [[nodiscard]] static constexpr std::string_view Version() noexcept {
        return "turbo-shape (solidcraft-kernel 0.68.0)";
    }

    /**
     * @brief Tests a stable SolidCraft operation name before dispatch.
     * @param operation Lowercase operation name such as box or offset_faces.
     * @return Native coverage. Unknown families are refused.
     */
    [[nodiscard]] static BackendSupport Supports(std::string_view operation) noexcept;

    /**
     * @brief Rebuilds and validates a detached body record in native order.
     * @param record Borrowed geometry and per-vertex tolerances.
     * @return Independent retained solid, or no value for rejected geometry.
     */
    [[nodiscard]] static std::optional<Form> Import(const BodyRecord& record);

    /**
     * @brief Exports a retained solid without converting a discrete mesh to a B-rep.
     * @param form Local solid or mesh.
     * @param history Optional ancestry owned by this exact result snapshot.
     * @return Detached geometry and supplied ancestry, or no value on refusal.
     */
    [[nodiscard]] static std::optional<BackendExport<BodyRecord>> Export(
        const Form&                        form,
        std::shared_ptr<const SplitRecord> history = {});

    /**
     * @brief Reports the router's preferred entry path independently of explicit exact exchange.
     * @return False because native records carry the complete tolerance metadata.
     */
    [[nodiscard]] static constexpr bool TakesExact() noexcept {
        return false;
    }

    /**
     * @brief Assembles a single closed shell and checks all geometry, uses and loops.
     * @param shell Exact native boundary with local edge and face references.
     * @return Retained body without operation history, or no value for invalid incidence.
     */
    [[nodiscard]] static std::optional<Form> ImportExact(const Boundary& shell);

    /**
     * @brief Exports native support geometry and ordered boundaries without tessellating.
     * @param form Local solid or mesh.
     * @param history Optional ancestry owned by this exact result snapshot.
     * @return Detached incidence with shared immutable supports or no value on refusal.
     */
    [[nodiscard]] static std::optional<BackendExport<Boundary>> ExportExact(
        const Form&                        form,
        std::shared_ptr<const SplitRecord> history = {});
};

}

#endif
