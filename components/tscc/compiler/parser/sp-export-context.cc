/**
 * @file sp-export-context.cc
 * @brief Implicit ambient exports.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Mark implicit exports in ambient declarations without explicit export lists.
 * @param node Source file or module declaration receiving the flag.
 * @param statements Block or file containing the direct statements, null for no body.
 */
void Parser::ExportContext(Node* node, const Node* statements) {
    if (!(node->flags_ & Flags::kAmbient)) {
        return;
    }

    /*
     * Export modifiers on individual declarations do not disable implicit exports.
     */
    if (statements) {
        for (const auto* statement : statements->Children()) {
            if (statement->kind_ == K::EXPORT_DECLARATION ||
                statement->kind_ == K::EXPORT_ASSIGNMENT) {
                return;
            }
        }
    }
    node->flags_ |= Flags::kExportContext;
}

}
