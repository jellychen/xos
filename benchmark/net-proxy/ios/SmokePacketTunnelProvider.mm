/**
 * @file SmokePacketTunnelProvider.mm
 * @brief Verifies a deployed iOS Packet Tunnel with a single isolated test route.
 */

#include "../udp-probe.h"

#include <net-proxy/tun/apple-packet-flow.h>

#include <chrono>
#include <new>

#import <NetworkExtension/NetworkExtension.h>

/**
 * @brief Owns the worker used for bounded reads from Apple's packet flow.
 */
@interface NXRSmokePacketTunnelProvider : NEPacketTunnelProvider {
    /**
     * @brief Serial worker which drains before completing an extension stop.
     */
    dispatch_queue_t probe_queue_;
}
@end

namespace {

/**
 * @brief Preserve the portable or native error code in the provider's NSError.
 * @param failure Packet device or probe error to return to the host.
 * @return Error with a readable reason and original numeric code.
 */
NSError* MakeError(std::error_code failure) {
    NSString* message = [NSString stringWithUTF8String:failure.message().c_str()];
    return
        [NSError errorWithDomain:@"org.xos.netproxy.packet-test"
                            code:failure.value()
                        userInfo:@{NSLocalizedDescriptionKey : message ?: @"Packet test failed"}];
}

}  // namespace

@implementation NXRSmokePacketTunnelProvider

/**
 * @brief Configure only the peer's documentation address, then adopt the packet flow.
 * @param options Start options supplied by the containing application.
 * @param completionHandler Reports success or the originating configuration error.
 */
- (void)startTunnelWithOptions:(NSDictionary<NSString*, NSObject*>*)options
             completionHandler:(void (^)(NSError*))completionHandler {
    static_cast<void>(options);
    probe_queue_ = dispatch_queue_create("org.xos.netproxy.packet-test", DISPATCH_QUEUE_SERIAL);
    NEPacketTunnelNetworkSettings* settings =
        [[NEPacketTunnelNetworkSettings alloc] initWithTunnelRemoteAddress:@"198.51.100.30"];
    NEIPv4Settings* ipv4  = [[NEIPv4Settings alloc] initWithAddresses:@[ @"198.51.100.29" ]
                                                         subnetMasks:@[ @"255.255.255.252" ]];
    ipv4.includedRoutes   = @[ [[NEIPv4Route alloc] initWithDestinationAddress:@"198.51.100.30"
                                                                  subnetMask:@"255.255.255.255"] ];
    settings.IPv4Settings = ipv4;
    settings.MTU          = @1500;
    __weak NXRSmokePacketTunnelProvider* weakProvider = self;
    [self setTunnelNetworkSettings:settings
                 completionHandler:^(NSError* configurationError) {
                   if (configurationError != nil) {
                       completionHandler(configurationError);
                       return;
                   }
                   NXRSmokePacketTunnelProvider* provider = weakProvider;
                   if (provider == nil) {
                       completionHandler(
                           MakeError(std::make_error_code(std::errc::operation_canceled)));
                       return;
                   }
                   try {
                       auto adopted = XOS::NetProxy::AdoptApplePacketFlow(provider.packetFlow);
                       if (!adopted) {
                           completionHandler(MakeError(adopted.GetError()));
                           return;
                       }
                       auto channel =
                           XOS::NetProxy::AsyncVirtualNetwork::Adopt(std::move(adopted).GetValue());
                       if (!channel) {
                           completionHandler(MakeError(channel.GetError()));
                           return;
                       }
                       // The test drives the native queue until the single probe completes.
                       auto network = std::make_shared<XOS::NetProxy::AsyncVirtualNetwork>(
                           std::move(channel).GetValue());
                       dispatch_async(provider->probe_queue_, ^{
                         const auto result = XOS::NetProxy::Benchmark::ReflectUdpProbe(
                             *network, XOS::Common::Deadline::After(std::chrono::seconds(10)));
                         if (result) {
                             NSLog(@"XOS VPN PASS packet I/O and traffic statistics");
                         } else {
                             [weakProvider cancelTunnelWithError:MakeError(result.GetError())];
                         }
                       });
                   } catch (const std::bad_alloc&) {
                       completionHandler(
                           MakeError(std::make_error_code(std::errc::not_enough_memory)));
                       return;
                   }
                   completionHandler(nil);
                 }];
}

/**
 * @brief Finish stopping only after the bounded packet worker releases its device.
 * @param reason Stop reason supplied by Network Extension.
 * @param completionHandler Signals that the provider may be torn down.
 */
- (void)stopTunnelWithReason:(NEProviderStopReason)reason
           completionHandler:(void (^)(void))completionHandler {
    static_cast<void>(reason);
    if (probe_queue_ == nil) {
        completionHandler();
        return;
    }
    dispatch_async(probe_queue_, completionHandler);
}

@end
