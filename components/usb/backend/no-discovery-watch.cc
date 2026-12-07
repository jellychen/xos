/**
 * @file no-discovery-watch.cc
 * @brief Selects direct device scans on platforms without topology notification support.
 */

#include "discovery-watch.h"

namespace XOS::Usb::Detail {

/**
 * @brief Report that this backend must scan the current inventory directly.
 * @return Null watcher.
 */
std::unique_ptr<DiscoveryWatch> WatchDiscovery() {
    return {};
}

}  // namespace XOS::Usb::Detail
