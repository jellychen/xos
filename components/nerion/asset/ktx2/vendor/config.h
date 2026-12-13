/**
 * @file config.h
 * @brief Private build configuration for the bundled Basis Universal transcoder.
 */

#ifndef NXR_ASSET_KTX2_VENDOR_CONFIG_H
#define NXR_ASSET_KTX2_VENDOR_CONFIG_H

// KHR_texture_basisu uses ETC1S and UASTC LDR, including Zstandard supercompression.
#define BASISD_SUPPORT_KTX2 1
#define BASISD_SUPPORT_KTX2_ZSTD 1

// Use the same private C++ namespaces in the transcoder and its Nerion caller. This lets
// the host link its own copy of Basis Universal without sharing the transcoder's symbols.
#define basist XOS::Nerion::Detail::BasisTranscoder
#define basisu XOS::Nerion::Detail::BasisU
#define astc_helpers XOS::Nerion::Detail::BasisAstcHelpers
#define basisu_astc XOS::Nerion::Detail::BasisAstc

#endif
