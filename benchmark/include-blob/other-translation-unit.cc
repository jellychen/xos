/**
 * @file other-translation-unit.cc
 * @brief Accesses the binary fixture independently of the main test.
 */

#include "other-translation-unit.h"
#include "include-blob/AllBytes.h"

namespace XOS::IncludeBlob::Test {

/**
 * @brief Reads the generated asset through the public view.
 * @return Pointer to the embedded file's static storage.
 */
const char* OtherAddress() noexcept {
    return Assets::AllBytes.CStr();
}

}
