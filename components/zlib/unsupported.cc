/**
 * @file unsupported.cc
 * @brief Keep native stream construction predictable for codecs absent from the target SDK.
 */

#include "codec.h"
#include "error.h"

namespace XOS::Zlib::Detail {

#if defined(XOS_ZLIB_NO_ZLIB)
/**
 * @brief Reject construction of an unavailable DEFLATE stream.
 * @throws Error Always reports unsupported.
 */
std::unique_ptr<Codec> MakeZlibCodec(Mode, const Options&) {
    throw Error(0, "unsupported", "zlib is unavailable");
}
#endif

#if defined(XOS_ZLIB_NO_BROTLI)
/**
 * @brief Reject construction of an unavailable Brotli stream.
 * @throws Error Always reports unsupported.
 */
std::unique_ptr<Codec> MakeBrotliCodec(Mode, const BrotliOptions&) {
    throw Error(0, "unsupported", "Brotli is unavailable");
}
#endif

#if defined(XOS_ZLIB_NO_ZSTD)
/**
 * @brief Reject construction of an unavailable Zstandard stream.
 * @throws Error Always reports unsupported.
 */
std::unique_ptr<Codec> MakeZstdCodec(Mode, const ZstdOptions&) {
    throw Error(0, "unsupported", "Zstandard is unavailable");
}
#endif

}  // namespace XOS::Zlib::Detail
