/**
 * @file include-blob-tests.cc
 * @brief Verifies byte fidelity, alignment, text access, and shared embedded storage.
 */

#include "other-translation-unit.h"
#include "../../components/include-blob/system-support.h"
#include "include-blob/AllBytes.h"
#include "include-blob/Empty.h"
#include "include-blob/HelloBlob.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

using XOS::Assets::AllBytes;
using XOS::Assets::Empty;
using XOS::Assets::HelloBlob;

static_assert(noexcept(XOS::IncludeBlob::IsCurrentSystemSupported()));
static_assert(XOS::IncludeBlob::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED);
static_assert(AllBytes.Support() == XOS::SystemSupport::SUPPORTED);
static_assert(HelloBlob.Support() == XOS::SystemSupport::SUPPORTED);
static_assert(Empty.Support() == XOS::SystemSupport::SUPPORTED);
static_assert(AllBytes.Size() == 256);
static_assert(Empty.IsEmpty());
static_assert(&XOS::Assets::AllBytes == &XOS::IncludeBlob::Assets::AllBytes);

/**
 * @brief Prints a diagnostic when a test condition fails, including in release builds.
 * @param condition Result of the check.
 * @param message Description of the condition being tested.
 * @return True when the check passes.
 */
[[nodiscard]] bool Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
    }
    return condition;
}

}

/**
 * @brief Tests generated assets without opening their original files.
 * @return Zero on success and one if a check fails.
 */
int main() {
    /*
     * The fixture contains each possible byte exactly once, in increasing order.
     */
    const auto bytes = AllBytes.Bytes();
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        if (!Check(std::to_integer<std::size_t>(bytes[index]) == index, "Wrong embedded byte")) {
            return 1;
        }
    }

    /*
     * Both views borrow the storage defined by the same link symbol.
     */
    const bool passed =
        Check(AllBytes.Data() == bytes.data(), "Byte accessors use different storage") &&
        Check(
            AllBytes.CStr() == XOS::IncludeBlob::Test::OtherAddress(), "Storage was duplicated") &&
        Check(reinterpret_cast<std::uintptr_t>(AllBytes.Data()) % 128 == 0, "Misaligned binary") &&
        Check(reinterpret_cast<std::uintptr_t>(HelloBlob.Data()) % 64 == 0, "Misaligned text") &&
        Check(AllBytes.CStr()[AllBytes.Size()] == '\0', "Binary sentinel was omitted") &&
        Check(
            AllBytes.Text().size() == 256 && AllBytes.Text().front() == '\0',
            "Text view stopped at an embedded NUL") &&
        Check(HelloBlob.Text() == "Hello, blob!", "Text bytes changed") &&
        Check(std::strcmp(HelloBlob.CStr(), "Hello, blob!") == 0, "Text is not NUL terminated") &&
        Check(Empty.Bytes().empty(), "Empty blob contains data") &&
        Check(Empty.Data() != nullptr, "Empty file marked unavailable") &&
        Check(Empty.CStr()[0] == '\0', "Empty blob sentinel was omitted");
    return passed ? 0 : 1;
}
