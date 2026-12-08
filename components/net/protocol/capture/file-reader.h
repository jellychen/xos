/**
 * @file file-reader.h
 * @brief Internal reader for regular PCAP and PCAPNG files.
 */

#ifndef NXR_NET_PROTOCOL_CAPTURE_FILE_READER_H
#define NXR_NET_PROTOCOL_CAPTURE_FILE_READER_H

#include "packet.h"

#include <filesystem>
#include <functional>

namespace Net::Detail {

/**
 * @brief Read a regular capture file and transfer decoded observations to its caller.
 * @param path Native path to a PCAP or PCAPNG file.
 * @param append Sink invoked synchronously with each owned observation in file order.
 * @throws Error If a file cannot be read, is malformed, or has no supported interface.
 * @throws Any exception thrown by append.
 */
void ReadCaptureFile(
    const std::filesystem::path&                 path,
    const std::function<void(CapturedPacket&&)>& append);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_CAPTURE_FILE_READER_H
