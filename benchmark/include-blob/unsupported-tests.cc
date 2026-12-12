/**
 * @file unsupported-tests.cc
 * @brief Verifies the public interface when the target cannot embed files.
 */

#include "../../components/include-blob/system-support.h"
#include "include-blob/AllBytes.h"
#include "include-blob/Empty.h"

using XOS::SystemSupport;
using XOS::Assets::AllBytes;
using XOS::Assets::Empty;

static_assert(XOS::IncludeBlob::IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED);
static_assert(AllBytes.Support() == SystemSupport::UNSUPPORTED);
static_assert(Empty.Support() == SystemSupport::UNSUPPORTED);

/**
 * @brief Checks that an unavailable asset never exposes the original storage.
 * @return Zero when both the native and portable paths report unavailable assets.
 */
int main() {
#if XOS_INCLUDE_BLOB_HAS_VIEWS
    static_assert(AllBytes.IsEmpty() && AllBytes.Size() == 0 && AllBytes.Text().empty());
    static_assert(AllBytes.CStr()[0] == '\0' && Empty.CStr()[0] == '\0');
    return AllBytes.Data() || Empty.Data() || !AllBytes.Bytes().empty() ? 1 : 0;
#else
    return 0;
#endif
}
