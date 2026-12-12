/**
 * @file constants.h
 * @brief Declares numeric and textual counterparts to node:zlib constants and codes.
 */

#ifndef NXR_COMPONENTS_ZLIB_CONSTANTS_H
#define NXR_COMPONENTS_ZLIB_CONSTANTS_H

#include <cstddef>
#include <string_view>

namespace XOS::Zlib::Constants {

// zlib flush operations.
/**
 * @brief Value of Node.js Z_NO_FLUSH.
 */
inline constexpr int kZNoFlush = 0;

/**
 * @brief Value of Node.js Z_PARTIAL_FLUSH.
 */
inline constexpr int kZPartialFlush = 1;

/**
 * @brief Value of Node.js Z_SYNC_FLUSH.
 */
inline constexpr int kZSyncFlush = 2;

/**
 * @brief Value of Node.js Z_FULL_FLUSH.
 */
inline constexpr int kZFullFlush = 3;

/**
 * @brief Value of Node.js Z_FINISH.
 */
inline constexpr int kZFinish = 4;

/**
 * @brief Value of Node.js Z_BLOCK.
 */
inline constexpr int kZBlock = 5;

// zlib status codes.
/**
 * @brief Value of Node.js Z_OK.
 */
inline constexpr int kZOk = 0;

/**
 * @brief Value of Node.js Z_STREAM_END.
 */
inline constexpr int kZStreamEnd = 1;

/**
 * @brief Value of Node.js Z_NEED_DICT.
 */
inline constexpr int kZNeedDict = 2;

/**
 * @brief Value of Node.js Z_ERRNO.
 */
inline constexpr int kZErrno = -1;

/**
 * @brief Value of Node.js Z_STREAM_ERROR.
 */
inline constexpr int kZStreamError = -2;

/**
 * @brief Value of Node.js Z_DATA_ERROR.
 */
inline constexpr int kZDataError = -3;

/**
 * @brief Value of Node.js Z_MEM_ERROR.
 */
inline constexpr int kZMemError = -4;

/**
 * @brief Value of Node.js Z_BUF_ERROR.
 */
inline constexpr int kZBufError = -5;

/**
 * @brief Value of Node.js Z_VERSION_ERROR.
 */
inline constexpr int kZVersionError = -6;

// zlib compression levels and strategies.
/**
 * @brief Value of Node.js Z_NO_COMPRESSION.
 */
inline constexpr int kZNoCompression = 0;

/**
 * @brief Value of Node.js Z_BEST_SPEED.
 */
inline constexpr int kZBestSpeed = 1;

/**
 * @brief Value of Node.js Z_BEST_COMPRESSION.
 */
inline constexpr int kZBestCompression = 9;

/**
 * @brief Value of Node.js Z_DEFAULT_COMPRESSION.
 */
inline constexpr int kZDefaultCompression = -1;

/**
 * @brief Value of Node.js Z_FILTERED.
 */
inline constexpr int kZFiltered = 1;

/**
 * @brief Value of Node.js Z_HUFFMAN_ONLY.
 */
inline constexpr int kZHuffmanOnly = 2;

/**
 * @brief Value of Node.js Z_RLE.
 */
inline constexpr int kZRle = 3;

/**
 * @brief Value of Node.js Z_FIXED.
 */
inline constexpr int kZFixed = 4;

/**
 * @brief Value of Node.js Z_DEFAULT_STRATEGY.
 */
inline constexpr int kZDefaultStrategy = 0;

// Codec identifiers and limits exposed by Node.js.
/**
 * @brief Value of Node.js DEFLATE.
 */
inline constexpr int kDeflate = 1;

/**
 * @brief Value of Node.js INFLATE.
 */
inline constexpr int kInflate = 2;

/**
 * @brief Value of Node.js GZIP.
 */
inline constexpr int kGzip = 3;

/**
 * @brief Value of Node.js GUNZIP.
 */
inline constexpr int kGunzip = 4;

/**
 * @brief Value of Node.js DEFLATERAW.
 */
inline constexpr int kDeflateraw = 5;

/**
 * @brief Value of Node.js INFLATERAW.
 */
inline constexpr int kInflateraw = 6;

/**
 * @brief Value of Node.js UNZIP.
 */
inline constexpr int kUnzip = 7;

/**
 * @brief Value of Node.js BROTLI_DECODE.
 */
inline constexpr int kBrotliDecode = 8;

/**
 * @brief Value of Node.js BROTLI_ENCODE.
 */
inline constexpr int kBrotliEncode = 9;

/**
 * @brief Value of Node.js ZSTD_DECOMPRESS.
 */
inline constexpr int kZstdDecompress = 11;

/**
 * @brief Value of Node.js ZSTD_COMPRESS.
 */
inline constexpr int kZstdCompress = 10;

// zlib window, output slab, memory, and level limits and defaults.
/**
 * @brief Value of Node.js Z_MIN_WINDOWBITS.
 */
inline constexpr int kZMinWindowbits = 8;

/**
 * @brief Value of Node.js Z_MAX_WINDOWBITS.
 */
inline constexpr int kZMaxWindowbits = 15;

/**
 * @brief Value of Node.js Z_DEFAULT_WINDOWBITS.
 */
inline constexpr int kZDefaultWindowbits = 15;

/**
 * @brief Value of Node.js Z_MIN_CHUNK.
 */
inline constexpr int kZMinChunk = 64;

/**
 * @brief Value of Node.js Z_MAX_CHUNK.
 */
inline constexpr std::size_t kZMaxChunk = static_cast<std::size_t>(-1);

/**
 * @brief Value of Node.js Z_DEFAULT_CHUNK.
 */
inline constexpr int kZDefaultChunk = 16384;

/**
 * @brief Value of Node.js Z_MIN_MEMLEVEL.
 */
inline constexpr int kZMinMemlevel = 1;

/**
 * @brief Value of Node.js Z_MAX_MEMLEVEL.
 */
inline constexpr int kZMaxMemlevel = 9;

/**
 * @brief Value of Node.js Z_DEFAULT_MEMLEVEL.
 */
inline constexpr int kZDefaultMemlevel = 8;

/**
 * @brief Value of Node.js Z_MIN_LEVEL.
 */
inline constexpr int kZMinLevel = -1;

/**
 * @brief Value of Node.js Z_MAX_LEVEL.
 */
inline constexpr int kZMaxLevel = 9;

/**
 * @brief Value of Node.js Z_DEFAULT_LEVEL.
 */
inline constexpr int kZDefaultLevel = -1;

// Brotli encoder operations, parameter keys, modes, and limits.
/**
 * @brief Value of Node.js BROTLI_OPERATION_PROCESS.
 */
inline constexpr int kBrotliOperationProcess = 0;

/**
 * @brief Value of Node.js BROTLI_OPERATION_FLUSH.
 */
inline constexpr int kBrotliOperationFlush = 1;

/**
 * @brief Value of Node.js BROTLI_OPERATION_FINISH.
 */
inline constexpr int kBrotliOperationFinish = 2;

/**
 * @brief Value of Node.js BROTLI_OPERATION_EMIT_METADATA.
 */
inline constexpr int kBrotliOperationEmitMetadata = 3;

/**
 * @brief Native parameter key for BROTLI_PARAM_MODE.
 */
inline constexpr int kBrotliParamMode = 0;

/**
 * @brief Value of Node.js BROTLI_MODE_GENERIC.
 */
inline constexpr int kBrotliModeGeneric = 0;

/**
 * @brief Value of Node.js BROTLI_MODE_TEXT.
 */
inline constexpr int kBrotliModeText = 1;

/**
 * @brief Value of Node.js BROTLI_MODE_FONT.
 */
inline constexpr int kBrotliModeFont = 2;

/**
 * @brief Value of Node.js BROTLI_DEFAULT_MODE.
 */
inline constexpr int kBrotliDefaultMode = 0;

/**
 * @brief Native parameter key for BROTLI_PARAM_QUALITY.
 */
inline constexpr int kBrotliParamQuality = 1;

/**
 * @brief Value of Node.js BROTLI_MIN_QUALITY.
 */
inline constexpr int kBrotliMinQuality = 0;

/**
 * @brief Value of Node.js BROTLI_MAX_QUALITY.
 */
inline constexpr int kBrotliMaxQuality = 11;

/**
 * @brief Value of Node.js BROTLI_DEFAULT_QUALITY.
 */
inline constexpr int kBrotliDefaultQuality = 11;

/**
 * @brief Native parameter key for BROTLI_PARAM_LGWIN.
 */
inline constexpr int kBrotliParamLgwin = 2;

/**
 * @brief Value of Node.js BROTLI_MIN_WINDOW_BITS.
 */
inline constexpr int kBrotliMinWindowBits = 10;

/**
 * @brief Value of Node.js BROTLI_MAX_WINDOW_BITS.
 */
inline constexpr int kBrotliMaxWindowBits = 24;

/**
 * @brief Value of Node.js BROTLI_LARGE_MAX_WINDOW_BITS.
 */
inline constexpr int kBrotliLargeMaxWindowBits = 30;

/**
 * @brief Value of Node.js BROTLI_DEFAULT_WINDOW.
 */
inline constexpr int kBrotliDefaultWindow = 22;

/**
 * @brief Native parameter key for BROTLI_PARAM_LGBLOCK.
 */
inline constexpr int kBrotliParamLgblock = 3;

/**
 * @brief Value of Node.js BROTLI_MIN_INPUT_BLOCK_BITS.
 */
inline constexpr int kBrotliMinInputBlockBits = 16;

/**
 * @brief Value of Node.js BROTLI_MAX_INPUT_BLOCK_BITS.
 */
inline constexpr int kBrotliMaxInputBlockBits = 24;

/**
 * @brief Native parameter key for BROTLI_PARAM_DISABLE_LITERAL_CONTEXT_MODELING.
 */
inline constexpr int kBrotliParamDisableLiteralContextModeling = 4;

/**
 * @brief Native parameter key for BROTLI_PARAM_SIZE_HINT.
 */
inline constexpr int kBrotliParamSizeHint = 5;

/**
 * @brief Native parameter key for BROTLI_PARAM_LARGE_WINDOW.
 */
inline constexpr int kBrotliParamLargeWindow = 6;

/**
 * @brief Native parameter key for BROTLI_PARAM_NPOSTFIX.
 */
inline constexpr int kBrotliParamNpostfix = 7;

/**
 * @brief Native parameter key for BROTLI_PARAM_NDIRECT.
 */
inline constexpr int kBrotliParamNdirect = 8;

// Brotli decoder parameter keys, results, and detailed statuses.
/**
 * @brief Value of Node.js BROTLI_DECODER_RESULT_ERROR.
 */
inline constexpr int kBrotliDecoderResultError = 0;

/**
 * @brief Value of Node.js BROTLI_DECODER_RESULT_SUCCESS.
 */
inline constexpr int kBrotliDecoderResultSuccess = 1;

/**
 * @brief Value of Node.js BROTLI_DECODER_RESULT_NEEDS_MORE_INPUT.
 */
inline constexpr int kBrotliDecoderResultNeedsMoreInput = 2;

/**
 * @brief Value of Node.js BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT.
 */
inline constexpr int kBrotliDecoderResultNeedsMoreOutput = 3;

/**
 * @brief Native parameter key for BROTLI_DECODER_PARAM_DISABLE_RING_BUFFER_REALLOCATION.
 */
inline constexpr int kBrotliDecoderParamDisableRingBufferReallocation = 0;

/**
 * @brief Native parameter key for BROTLI_DECODER_PARAM_LARGE_WINDOW.
 */
inline constexpr int kBrotliDecoderParamLargeWindow = 1;

/**
 * @brief Value of Node.js BROTLI_DECODER_NO_ERROR.
 */
inline constexpr int kBrotliDecoderNoError = 0;

/**
 * @brief Value of Node.js BROTLI_DECODER_SUCCESS.
 */
inline constexpr int kBrotliDecoderSuccess = 1;

/**
 * @brief Value of Node.js BROTLI_DECODER_NEEDS_MORE_INPUT.
 */
inline constexpr int kBrotliDecoderNeedsMoreInput = 2;

/**
 * @brief Value of Node.js BROTLI_DECODER_NEEDS_MORE_OUTPUT.
 */
inline constexpr int kBrotliDecoderNeedsMoreOutput = 3;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_EXUBERANT_NIBBLE.
 */
inline constexpr int kBrotliDecoderErrorFormatExuberantNibble = -1;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_RESERVED.
 */
inline constexpr int kBrotliDecoderErrorFormatReserved = -2;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_EXUBERANT_META_NIBBLE.
 */
inline constexpr int kBrotliDecoderErrorFormatExuberantMetaNibble = -3;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_SIMPLE_HUFFMAN_ALPHABET.
 */
inline constexpr int kBrotliDecoderErrorFormatSimpleHuffmanAlphabet = -4;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_SIMPLE_HUFFMAN_SAME.
 */
inline constexpr int kBrotliDecoderErrorFormatSimpleHuffmanSame = -5;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_CL_SPACE.
 */
inline constexpr int kBrotliDecoderErrorFormatClSpace = -6;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_HUFFMAN_SPACE.
 */
inline constexpr int kBrotliDecoderErrorFormatHuffmanSpace = -7;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_CONTEXT_MAP_REPEAT.
 */
inline constexpr int kBrotliDecoderErrorFormatContextMapRepeat = -8;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_BLOCK_LENGTH_1.
 */
inline constexpr int kBrotliDecoderErrorFormatBlockLength1 = -9;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_BLOCK_LENGTH_2.
 */
inline constexpr int kBrotliDecoderErrorFormatBlockLength2 = -10;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_TRANSFORM.
 */
inline constexpr int kBrotliDecoderErrorFormatTransform = -11;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_DICTIONARY.
 */
inline constexpr int kBrotliDecoderErrorFormatDictionary = -12;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_WINDOW_BITS.
 */
inline constexpr int kBrotliDecoderErrorFormatWindowBits = -13;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_PADDING_1.
 */
inline constexpr int kBrotliDecoderErrorFormatPadding1 = -14;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_PADDING_2.
 */
inline constexpr int kBrotliDecoderErrorFormatPadding2 = -15;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_FORMAT_DISTANCE.
 */
inline constexpr int kBrotliDecoderErrorFormatDistance = -16;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_DICTIONARY_NOT_SET.
 */
inline constexpr int kBrotliDecoderErrorDictionaryNotSet = -19;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_INVALID_ARGUMENTS.
 */
inline constexpr int kBrotliDecoderErrorInvalidArguments = -20;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_ALLOC_CONTEXT_MODES.
 */
inline constexpr int kBrotliDecoderErrorAllocContextModes = -21;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_ALLOC_TREE_GROUPS.
 */
inline constexpr int kBrotliDecoderErrorAllocTreeGroups = -22;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_ALLOC_CONTEXT_MAP.
 */
inline constexpr int kBrotliDecoderErrorAllocContextMap = -25;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_ALLOC_RING_BUFFER_1.
 */
inline constexpr int kBrotliDecoderErrorAllocRingBuffer1 = -26;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_ALLOC_RING_BUFFER_2.
 */
inline constexpr int kBrotliDecoderErrorAllocRingBuffer2 = -27;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_ALLOC_BLOCK_TYPE_TREES.
 */
inline constexpr int kBrotliDecoderErrorAllocBlockTypeTrees = -30;

/**
 * @brief Native status code for BROTLI_DECODER_ERROR_UNREACHABLE.
 */
inline constexpr int kBrotliDecoderErrorUnreachable = -31;

// Zstandard operations, strategies, parameter keys, default level, and error codes.
/**
 * @brief Value of Node.js ZSTD_e_continue.
 */
inline constexpr int kZstdEContinue = 0;

/**
 * @brief Value of Node.js ZSTD_e_flush.
 */
inline constexpr int kZstdEFlush = 1;

/**
 * @brief Value of Node.js ZSTD_e_end.
 */
inline constexpr int kZstdEEnd = 2;

/**
 * @brief Value of Node.js ZSTD_fast.
 */
inline constexpr int kZstdFast = 1;

/**
 * @brief Value of Node.js ZSTD_dfast.
 */
inline constexpr int kZstdDfast = 2;

/**
 * @brief Value of Node.js ZSTD_greedy.
 */
inline constexpr int kZstdGreedy = 3;

/**
 * @brief Value of Node.js ZSTD_lazy.
 */
inline constexpr int kZstdLazy = 4;

/**
 * @brief Value of Node.js ZSTD_lazy2.
 */
inline constexpr int kZstdLazy2 = 5;

/**
 * @brief Value of Node.js ZSTD_btlazy2.
 */
inline constexpr int kZstdBtlazy2 = 6;

/**
 * @brief Value of Node.js ZSTD_btopt.
 */
inline constexpr int kZstdBtopt = 7;

/**
 * @brief Value of Node.js ZSTD_btultra.
 */
inline constexpr int kZstdBtultra = 8;

/**
 * @brief Value of Node.js ZSTD_btultra2.
 */
inline constexpr int kZstdBtultra2 = 9;

/**
 * @brief Native parameter key for ZSTD_c_compressionLevel.
 */
inline constexpr int kZstdCCompressionLevel = 100;

/**
 * @brief Native parameter key for ZSTD_c_windowLog.
 */
inline constexpr int kZstdCWindowLog = 101;

/**
 * @brief Native parameter key for ZSTD_c_hashLog.
 */
inline constexpr int kZstdCHashLog = 102;

/**
 * @brief Native parameter key for ZSTD_c_chainLog.
 */
inline constexpr int kZstdCChainLog = 103;

/**
 * @brief Native parameter key for ZSTD_c_searchLog.
 */
inline constexpr int kZstdCSearchLog = 104;

/**
 * @brief Native parameter key for ZSTD_c_minMatch.
 */
inline constexpr int kZstdCMinMatch = 105;

/**
 * @brief Native parameter key for ZSTD_c_targetLength.
 */
inline constexpr int kZstdCTargetLength = 106;

/**
 * @brief Native parameter key for ZSTD_c_strategy.
 */
inline constexpr int kZstdCStrategy = 107;

/**
 * @brief Native parameter key for ZSTD_c_enableLongDistanceMatching.
 */
inline constexpr int kZstdCEnableLongDistanceMatching = 160;

/**
 * @brief Native parameter key for ZSTD_c_ldmHashLog.
 */
inline constexpr int kZstdCLdmHashLog = 161;

/**
 * @brief Native parameter key for ZSTD_c_ldmMinMatch.
 */
inline constexpr int kZstdCLdmMinMatch = 162;

/**
 * @brief Native parameter key for ZSTD_c_ldmBucketSizeLog.
 */
inline constexpr int kZstdCLdmBucketSizeLog = 163;

/**
 * @brief Native parameter key for ZSTD_c_ldmHashRateLog.
 */
inline constexpr int kZstdCLdmHashRateLog = 164;

/**
 * @brief Native parameter key for ZSTD_c_contentSizeFlag.
 */
inline constexpr int kZstdCContentSizeFlag = 200;

/**
 * @brief Native parameter key for ZSTD_c_checksumFlag.
 */
inline constexpr int kZstdCChecksumFlag = 201;

/**
 * @brief Native parameter key for ZSTD_c_dictIDFlag.
 */
inline constexpr int kZstdCDictIDFlag = 202;

/**
 * @brief Native parameter key for ZSTD_c_nbWorkers.
 */
inline constexpr int kZstdCNbWorkers = 400;

/**
 * @brief Native parameter key for ZSTD_c_jobSize.
 */
inline constexpr int kZstdCJobSize = 401;

/**
 * @brief Native parameter key for ZSTD_c_overlapLog.
 */
inline constexpr int kZstdCOverlapLog = 402;

/**
 * @brief Native parameter key for ZSTD_d_windowLogMax.
 */
inline constexpr int kZstdDWindowLogMax = 100;

/**
 * @brief Value of Node.js ZSTD_CLEVEL_DEFAULT.
 */
inline constexpr int kZstdClevelDefault = 3;

/**
 * @brief Native status code for ZSTD_error_no_error.
 */
inline constexpr int kZstdErrorNoError = 0;

/**
 * @brief Native status code for ZSTD_error_GENERIC.
 */
inline constexpr int kZstdErrorGeneric = 1;

/**
 * @brief Native status code for ZSTD_error_prefix_unknown.
 */
inline constexpr int kZstdErrorPrefixUnknown = 10;

/**
 * @brief Native status code for ZSTD_error_version_unsupported.
 */
inline constexpr int kZstdErrorVersionUnsupported = 12;

/**
 * @brief Native status code for ZSTD_error_frameParameter_unsupported.
 */
inline constexpr int kZstdErrorFrameParameterUnsupported = 14;

/**
 * @brief Native status code for ZSTD_error_frameParameter_windowTooLarge.
 */
inline constexpr int kZstdErrorFrameParameterWindowTooLarge = 16;

/**
 * @brief Native status code for ZSTD_error_corruption_detected.
 */
inline constexpr int kZstdErrorCorruptionDetected = 20;

/**
 * @brief Native status code for ZSTD_error_checksum_wrong.
 */
inline constexpr int kZstdErrorChecksumWrong = 22;

/**
 * @brief Native status code for ZSTD_error_literals_headerWrong.
 */
inline constexpr int kZstdErrorLiteralsHeaderWrong = 24;

/**
 * @brief Native status code for ZSTD_error_dictionary_corrupted.
 */
inline constexpr int kZstdErrorDictionaryCorrupted = 30;

/**
 * @brief Native status code for ZSTD_error_dictionary_wrong.
 */
inline constexpr int kZstdErrorDictionaryWrong = 32;

/**
 * @brief Native status code for ZSTD_error_dictionaryCreation_failed.
 */
inline constexpr int kZstdErrorDictionaryCreationFailed = 34;

/**
 * @brief Native status code for ZSTD_error_parameter_unsupported.
 */
inline constexpr int kZstdErrorParameterUnsupported = 40;

/**
 * @brief Native status code for ZSTD_error_parameter_combination_unsupported.
 */
inline constexpr int kZstdErrorParameterCombinationUnsupported = 41;

/**
 * @brief Native status code for ZSTD_error_parameter_outOfBound.
 */
inline constexpr int kZstdErrorParameterOutOfBound = 42;

/**
 * @brief Native status code for ZSTD_error_tableLog_tooLarge.
 */
inline constexpr int kZstdErrorTableLogTooLarge = 44;

/**
 * @brief Native status code for ZSTD_error_maxSymbolValue_tooLarge.
 */
inline constexpr int kZstdErrorMaxSymbolValueTooLarge = 46;

/**
 * @brief Native status code for ZSTD_error_maxSymbolValue_tooSmall.
 */
inline constexpr int kZstdErrorMaxSymbolValueTooSmall = 48;

/**
 * @brief Native status code for ZSTD_error_stabilityCondition_notRespected.
 */
inline constexpr int kZstdErrorStabilityConditionNotRespected = 50;

/**
 * @brief Native status code for ZSTD_error_stage_wrong.
 */
inline constexpr int kZstdErrorStageWrong = 60;

/**
 * @brief Native status code for ZSTD_error_init_missing.
 */
inline constexpr int kZstdErrorInitMissing = 62;

/**
 * @brief Native status code for ZSTD_error_memory_allocation.
 */
inline constexpr int kZstdErrorMemoryAllocation = 64;

/**
 * @brief Native status code for ZSTD_error_workSpace_tooSmall.
 */
inline constexpr int kZstdErrorWorkSpaceTooSmall = 66;

/**
 * @brief Native status code for ZSTD_error_dstSize_tooSmall.
 */
inline constexpr int kZstdErrorDstSizeTooSmall = 70;

/**
 * @brief Native status code for ZSTD_error_srcSize_wrong.
 */
inline constexpr int kZstdErrorSrcSizeWrong = 72;

/**
 * @brief Native status code for ZSTD_error_dstBuffer_null.
 */
inline constexpr int kZstdErrorDstBufferNull = 74;

/**
 * @brief Native status code for ZSTD_error_noForwardProgress_destFull.
 */
inline constexpr int kZstdErrorNoForwardProgressDestFull = 80;

/**
 * @brief Native status code for ZSTD_error_noForwardProgress_inputEmpty.
 */
inline constexpr int kZstdErrorNoForwardProgressInputEmpty = 82;

/**
 * @brief Return the version number of the linked zlib headers.
 * @return The native packed version number corresponding to ZLIB_VERNUM, or zero without zlib.
 */
[[nodiscard]] int ZlibVersionNumber() noexcept;

}  // namespace XOS::Zlib::Constants

namespace XOS::Zlib::Codes {

/**
 * @brief Look up the symbolic name corresponding to a zlib status code.
 * @param status Native zlib status.
 * @return The static status name, or an empty view for an unknown code.
 */
[[nodiscard]] std::string_view Name(int status) noexcept;

/**
 * @brief Look up a zlib status code by its case-sensitive symbolic name.
 * @param name Name borrowed for the call.
 * @param status Receives the native status if it is known.
 * @return True when the name is recognized.
 */
[[nodiscard]] bool Value(std::string_view name, int& status) noexcept;

}  // namespace XOS::Zlib::Codes

#endif
