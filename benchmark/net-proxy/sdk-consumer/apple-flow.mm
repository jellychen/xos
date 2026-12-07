/**
 * @file apple-flow.mm
 * @brief Checks the installed Objective-C++ bridge and its transitive Apple framework links.
 */

#include <net-proxy/tun/apple-packet-flow.h>

#include <cstdlib>

#import <Foundation/Foundation.h>

/**
 * @brief Exercise the bridge safely without starting a VPN or changing network settings.
 * @return Zero if a null packet flow is rejected by the linked SDK.
 */
int main() {
    @autoreleasepool {
        const auto result = XOS::NetProxy::AdoptApplePacketFlow(nil);
        return !result && result.GetError() == std::errc::invalid_argument ? EXIT_SUCCESS
                                                                           : EXIT_FAILURE;
    }
}
