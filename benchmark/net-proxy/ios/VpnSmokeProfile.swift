import Darwin
import Foundation
import NetworkExtension

/// A one-shot test profile that owns only the configuration it creates.
@MainActor
final class VpnSmokeProfile {
    private let manager_: NETunnelProviderManager

    private init(_ manager: NETunnelProviderManager) {
        manager_ = manager
    }

    /// Save the test profile and request the system VPN connection.
    static func Start(providerBundleID: String) async throws -> VpnSmokeProfile {
        let installed = try await NETunnelProviderManager.loadAllFromPreferences()
        guard !installed.contains(where: {
            ($0.protocolConfiguration as? NETunnelProviderProtocol)?.providerBundleIdentifier
                == providerBundleID
        }) else {
            throw Failure.existingProfile
        }

        let config = NETunnelProviderProtocol()
        config.providerBundleIdentifier = providerBundleID
        config.serverAddress = "198.51.100.30"
        let manager = NETunnelProviderManager()
        manager.localizedDescription = "XOS VPN packet test"
        manager.protocolConfiguration = config
        manager.isEnabled = true
        // This save is where the system may present the VPN permission dialog.
        try await manager.saveToPreferences()
        do {
            try await manager.loadFromPreferences()
            try manager.connection.startVPNTunnel()
        } catch {
            try await RemoveAfterFailure(manager, cause: error)
            throw error
        }
        return VpnSmokeProfile(manager)
    }

    /// Wait for the extension to publish its route before sending the UDP fixture.
    func WaitUntilConnected() async throws {
        let clock = ContinuousClock()
        let deadline = clock.now.advanced(by: .seconds(15))
        var wasConnecting = false
        while clock.now < deadline {
            let status = manager_.connection.status
            switch status {
            case .connected: return
            case .connecting: wasConnecting = true
            case .invalid: throw Failure.disconnected
            case .disconnected where wasConnecting: throw Failure.disconnected
            default: break
            }
            try await Task.sleep(for: .milliseconds(100))
        }
        throw Failure.timeout
    }

    /// Stop the tunnel, wait for cleanup and delete only this owned test profile.
    func Stop() async throws {
        manager_.connection.stopVPNTunnel()
        // Use a separate task so cancellation of a packet test cannot interrupt profile removal.
        try await Task { @MainActor in
            let clock = ContinuousClock()
            let deadline = clock.now.advanced(by: .seconds(15))
            while clock.now < deadline {
                let status = manager_.connection.status
                if status == .disconnected || status == .invalid {
                    try await manager_.removeFromPreferences()
                    return
                }
                try await Task.sleep(for: .milliseconds(100))
            }
            throw Failure.timeout
        }.value
    }

    /// Exercise the IPv4 test route without blocking the application main thread.
    static func VerifyUdp() async throws {
        try await withCheckedThrowingContinuation { continuation in
            DispatchQueue.global(qos: .userInitiated).async {
                continuation.resume(with: Result { try VerifyUdpBlocking() })
            }
        }
    }

    /// Remove a profile saved before a failed start, preserving both errors if cleanup fails.
    private static func RemoveAfterFailure(
        _ manager: NETunnelProviderManager, cause: any Error
    ) async throws {
        do {
            try await manager.removeFromPreferences()
        } catch {
            throw Failure.cleanup(original: cause, removal: error)
        }
    }

    /// Send the same payload expected by the provider and require its exact reply.
    nonisolated private static func VerifyUdpBlocking() throws {
        let fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)
        guard fd != -1 else { throw SocketError() }
        defer { close(fd) }
        var timeout = timeval(tv_sec: 2, tv_usec: 0)
        guard setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                         socklen_t(MemoryLayout<timeval>.size)) == 0 else {
            throw SocketError()
        }
        var peer = sockaddr_in()
        peer.sin_family = sa_family_t(AF_INET)
        peer.sin_port = in_port_t(5051).bigEndian
        guard inet_pton(AF_INET, "198.51.100.30", &peer.sin_addr) == 1 else {
            throw Failure.invalidFixture
        }
        let connected = withUnsafePointer(to: &peer) { address in
            address.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        guard connected == 0 else { throw SocketError() }
        let payload = Array("xos-ping".utf8)
        let length = payload.withUnsafeBytes { send(fd, $0.baseAddress, $0.count, 0) }
        guard length == payload.count else { throw SocketError() }
        var reply = [UInt8](repeating: 0, count: payload.count + 1)
        let received = reply.withUnsafeMutableBytes { recv(fd, $0.baseAddress, $0.count, 0) }
        guard received >= 0 else { throw SocketError() }
        guard received == payload.count && reply.prefix(received).elementsEqual(payload) else {
            throw Failure.invalidFixture
        }
    }

    /// Return the numeric POSIX error from the last socket operation.
    nonisolated private static func SocketError() -> NSError {
        NSError(domain: NSPOSIXErrorDomain, code: Int(errno))
    }

    /// Distinguish invalid fixtures and profile lifecycle failures.
    enum Failure: LocalizedError {
        case existingProfile
        case disconnected
        case timeout
        case invalidFixture
        case cleanup(original: any Error, removal: any Error)

        var errorDescription: String? {
            switch self {
            case .existingProfile: "An earlier XOS test profile must be removed first."
            case .disconnected: "The VPN disconnected before the packet exchange."
            case .timeout: "The VPN did not change state before the deadline."
            case .invalidFixture: "The test packet did not match the expected UDP payload."
            case let .cleanup(original, removal): "\(original.localizedDescription) Cleanup: \(removal.localizedDescription)"
            }
        }
    }
}
