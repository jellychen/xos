/**
 * @file sp-precise.h
 * @brief Propagates precise qualifiers after all shader writes are available.
 */

#ifndef GLSL_SP_PRECISE_H
#define GLSL_SP_PRECISE_H

namespace GLSL {

class IrAggregate;

/**
 * @brief Marks arithmetic and object uses that feed precise destinations or return values.
 * @param root Completed translation unit containing source declarations and executable syntax.
 */
void SpPropagatePrecise(IrAggregate& root);

}

#endif
