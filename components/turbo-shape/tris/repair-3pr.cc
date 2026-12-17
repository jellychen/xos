/**
 * @file repair-3pr.cc
 * @brief Repair 3pr for triangle mesh.
 */

#include "repair-3pr.h"

#include "tris.h"

namespace XOS::TS {

/**
 * @brief Initializes the tris repair3d printer with its default state.
 */
TrisRepair3dPrinter::TrisRepair3dPrinter() {
}

/**
 * @brief Updates the tris.
 * @param tris Shared tris handle.
 */
void TrisRepair3dPrinter::SetTris(std::shared_ptr<Tris> tris) {
    soup_.reset();
    tris_ = std::move(tris);
}

/**
 * @brief Retrieves the result soup.
 * @return Shared ownership of the resulting soup.
 */
std::shared_ptr<Soup> TrisRepair3dPrinter::GetResultSoup() const {
    return soup_;
}

}
