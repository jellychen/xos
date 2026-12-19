/**
 * @file inspector-troubleshoot.h
 * @brief Read-only validation of polygon surfaces and their open boundaries.
 */

#ifndef TS_SURFACE_INSPECTOR_TROUBLESHOOT_H
#define TS_SURFACE_INSPECTOR_TROUBLESHOOT_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "mesh.h"

namespace XOS::TS::Surface {

/**
 * @brief Borrows a mesh for bounded, linear-time surface integrity checks.
 */
class TroubleshootInspector final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Borrows the surface without retaining ownership.
     * @param mesh Mesh that must outlive the inspector.
     * @throws std::invalid_argument When the supplied mesh is null.
     */
    explicit TroubleshootInspector(const Mesh* mesh);

    /**
     * @brief Validates connected fans, edge uniqueness, face cycles and boundary loops.
     * @param requireClosed Reject an empty mesh and all open rims for a solid result.
     * @param geometry Also check finite positions, edge lengths and polygon area.
     * @throws std::runtime_error On a malformed surface, including isolated or wire geometry.
     */
    void Check(bool requireClosed = false, bool geometry = true) const;

    /**
     * @brief Verifies a candidate against an immutable, already checked input.
     * @param verified Valid input version retained throughout the edit.
     * @param requireClosed Same closure policy used to verify the input.
     * @return True if all inherited topology and new geometry satisfy the policy.
     * @pre The input passed Check with the same policy before the first edit.
     */
    [[nodiscard]] bool IsValidUpdate(const Mesh& verified, bool requireClosed = false) const;

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    const Mesh* mesh_ = nullptr;
};

}

#endif
