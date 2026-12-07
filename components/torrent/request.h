/**
 * @file request.h
 * @brief Owns the inputs needed to open a torrent on the dispatcher.
 */

#ifndef XOS_TORRENT_REQUEST_H
#define XOS_TORRENT_REQUEST_H

#include "peer.h"
#include "source.h"

#include <filesystem>
#include <vector>

namespace XOS::Torrent::Detail {

/**
 * @brief Inputs copied from the caller before a download is queued.
 */
struct Request {
    /**
     * @brief Local metadata or magnet link.
     */
    Source source_;
    /**
     * @brief Directory to check and write for this torrent.
     */
    std::filesystem::path destination_;
    /**
     * @brief Additional endpoints to try at startup.
     */
    std::vector<Peer> peers_;
};

}

#endif
