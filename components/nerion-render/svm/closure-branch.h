/**
 * @file closure-branch.h
 * @brief Preserve shader mix dependencies until the final surface is known.
 */

#ifndef NXR_RENDER_SVM_CLOSURE_BRANCH_H
#define NXR_RENDER_SVM_CLOSURE_BRANCH_H

#include "compiler.h"
#include "../scene/material/standard.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Temporary edges in the surface compiler's topological order.
 * @details All pointers borrow the compiler's live operand table. Publication
 * resolves these edges into owned leaves and removes every temporary address.
 */
struct ClosureBranch {
    /**
     * @brief Result identity and two previously evaluated input surfaces.
     */
    const MeshStandardMaterial *output_, *first_, *second_;

    /**
     * @brief Independent edge multipliers. Addition has two unit edges.
     */
    SvmValue first_weight_, second_weight_;
};

}

#endif
