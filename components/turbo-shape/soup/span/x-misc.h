/**
 * @file x-misc.h
 * @brief X misc for polygon soup.
 */

#ifndef TS_SOUP_SPAN_X_MISC_H
#define TS_SOUP_SPAN_X_MISC_H

#include "base/require.h"

namespace XOS::TS::Span {

/**
 * @brief Transfers the backing storage and relinquishes ownership at the source.
 * @param a First operand.
 * @param b Second operand.
 */
template <class T0, class T1>
inline void TransferOwnership(T0& a, T1& b) {
    a.TransferOwnershipTo(b);
}

}

#endif
