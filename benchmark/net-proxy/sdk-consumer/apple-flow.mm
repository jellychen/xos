/**
 * @file apple-flow.mm
 * @brief Checks the installed Objective-C++ bridge and its transitive Apple framework links.
 */

#include <net-proxy/tun/apple-packet-flow.h>
#include <net-proxy/tun/async-virtual-network.h>

#include <array>
#include <cstdlib>
#include <utility>

#if TARGET_OS_WATCH
/**
 * @brief Check that the watchOS SDK rejects packet tunnels without NetworkExtension.
 * @return Zero when the bridge reports unsupported.
 */
int main() {
    const auto flow = XOS::NetProxy::AdoptApplePacketFlow(nullptr);
    return !flow && flow.GetError() == std::errc::operation_not_supported ? EXIT_SUCCESS
                                                                          : EXIT_FAILURE;
}
#else
#import <Foundation/Foundation.h>
#import <NetworkExtension/NetworkExtension.h>

/**
 * @brief Holds the packet callback so the test can deliver it after submission.
 */
@interface NXRPacketFlowFixture : NSObject

/**
 * @brief Callback retained until the test supplies a packet.
 */
@property(nonatomic, copy) void (^pendingRead)(NSArray<NSData*>*, NSArray<NSNumber*>*);

/**
 * @brief Save the callback supplied by the packet adapter.
 * @param handler Completion to invoke after the channel dispatches.
 */
- (void)readPacketsWithCompletionHandler:(void (^)(NSArray<NSData*>*, NSArray<NSNumber*>*))handler;

@end

@implementation NXRPacketFlowFixture

/**
 * @brief Retain the completion using the Network Extension method signature.
 * @param handler Completion to invoke later.
 */
- (void)readPacketsWithCompletionHandler:(void (^)(NSArray<NSData*>*, NSArray<NSNumber*>*))handler {
    self.pendingRead = handler;
}

@end

/**
 * @brief Test bridge linking and native callback delivery without creating a VPN.
 * @return Zero if a deferred packet is received and counted.
 */
int main() {
    @autoreleasepool {
        using namespace XOS::NetProxy;
        if (@available(tvOS 17.0, *)) {
            const auto missing = AdoptApplePacketFlow(nil);
            if (missing || missing.GetError() != std::errc::invalid_argument) {
                return EXIT_FAILURE;
            }
            auto* fixture = [[NXRPacketFlowFixture alloc] init];
            auto  flow    = AdoptApplePacketFlow((NEPacketTunnelFlow*)fixture);
            if (!flow) {
                return EXIT_FAILURE;
            }
            auto channel = AsyncVirtualNetwork::Adopt(std::move(flow).GetValue());
            if (!channel) {
                return EXIT_FAILURE;
            }
            std::array<std::byte, 20>     buffer;
            std::array<PacketReadSlot, 1> slots{{{.buffer_ = buffer}}};
            auto&                         network = channel.GetValue();
            if (!network.SubmitRead(slots) || network.Dispatch().read_ || !fixture.pendingRead) {
                return EXIT_FAILURE;
            }
            const std::array<unsigned char, 20> data{0x45, 0, 0, 20};
            NSData* packet = [NSData dataWithBytes:data.data() length:data.size()];
            fixture.pendingRead(@[ packet ], @[ @2 ]);
            const auto complete = network.Dispatch();
            return complete.read_ && *complete.read_ && complete.read_->GetValue() == 1 &&
                           slots[0].GetPacket().size() == data.size() &&
                           network.GetTrafficStats().packets_from_system_ == 1
                       ? EXIT_SUCCESS
                       : EXIT_FAILURE;
        }
        const auto unsupported = AdoptApplePacketFlow(nil);
        return !unsupported && unsupported.GetError() == std::errc::operation_not_supported
                   ? EXIT_SUCCESS
                   : EXIT_FAILURE;
    }
}
#endif
