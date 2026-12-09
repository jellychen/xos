/**
 * @file error.cc
 * @brief Formats errors from the ONNX convenience APIs.
 */

#include "error.h"

namespace XOS::Onnx {

/**
 * @brief Combines the operation and underlying diagnostic for display.
 * @return Owned diagnostic text.
 */
std::string Error::GetDescription() const {
    if (operation_.empty()) {
        return message_;
    }
    return operation_ + ": " + message_;
}

}
