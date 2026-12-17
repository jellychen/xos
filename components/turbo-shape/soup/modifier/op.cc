/**
 * @file op.cc
 * @brief Op for polygon soup.
 */

#include "op.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup operation from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 */
SoupOP::SoupOP(Soup* soup) : soup_(soup) {
}

/**
 * @brief Selects the polygon soup used by subsequent operations.
 * @param soup Polygon soup borrowed for the operation.
 */
void SoupOP::SetSoup(Soup* soup) {
    soup_ = soup;
}

}
