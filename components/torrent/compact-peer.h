/**
 * @file compact-peer.h
 * @brief Decodes compact IPv4 and IPv6 endpoints shared by trackers and DHT.
 */

#ifndef XOS_TORRENT_COMPACT_PEER_H
#define XOS_TORRENT_COMPACT_PEER_H

#include "peer.h"

#include <string_view>

namespace XOS::Torrent::Detail {

/**
 * @brief Converts a six-byte or eighteen-byte endpoint to a numeric address and port.
 * @param bytes Compact network-order address followed by the port.
 * @return Decoded endpoint.
 */
[[nodiscard]] Peer DecodePeer(std::string_view bytes);

}

#endif
