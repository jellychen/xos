/**
 * @file repair-3pr.h
 * @brief Repair 3pr for triangle mesh.
 */

#ifndef TS_TRIS_REPAIR_3PR_H
#define TS_TRIS_REPAIR_3PR_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "surface/mesh.h"
#include "soup/soup.h"

namespace XOS::TS {

class Tris;

/**
 * @brief Tris repair3d printer for indexed triangles.
 */
class TrisRepair3dPrinter final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the tris repair3d printer with its default state.
     */
    TrisRepair3dPrinter();

    /**
     * @brief Updates the tris.
     * @param tris Shared tris handle.
     */
    void SetTris(std::shared_ptr<Tris> tris);

    /**
     * @brief Attempts to repair.
     * @return True on success, false if the input or operation is invalid.
     */
    bool TryRepair();

    /**
     * @brief Retrieves the result soup.
     * @return Shared ownership of the resulting soup.
     */
    std::shared_ptr<Soup> GetResultSoup() const;

private:

    /**
     * @brief Shared ownership of the tris.
     */
    std::shared_ptr<Tris> tris_;

    /**
     * @brief Polygon soup associated with the current operation.
     */
    std::shared_ptr<Soup> soup_;
};

}

#endif
