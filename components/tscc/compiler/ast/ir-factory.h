/**
 * @file ir-factory.h
 * @brief Internal construction boundary for typed syntax nodes.
 */

#ifndef TSCC_AST_IR_FACTORY_H
#define TSCC_AST_IR_FACTORY_H

#include "ir-node.h"

namespace XOS::TSCC::Detail {

/**
 * @brief Initialize an unused node slot with its concrete syntax type.
 * @param kind TypeScript syntax category.
 * @param storage Aligned memory large enough for a Node.
 * @param pool Arena storage for tree links.
 * @return Arena-owned node in the supplied slot.
 * @throws std::out_of_range For a non-constructible kind.
 */
[[nodiscard]] Node* ConstructNode(Kind kind, void* storage, std::pmr::memory_resource* pool);

}

#endif
