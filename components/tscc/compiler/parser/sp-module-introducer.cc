/**
 * @file sp-module-introducer.cc
 * @brief ModuleIntroducer recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ModuleIntroducer production.
 * @code
 * <ModuleIntroducer> ::= "namespace"
 *     | "module"
 * @endcode
 */
void Parser::ModuleIntroducer() {
    if (!Take(K::NAMESPACE_KEYWORD)) {
        Expect(K::MODULE_KEYWORD);
    }
}

}
