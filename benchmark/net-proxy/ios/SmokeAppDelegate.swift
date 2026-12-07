import UIKit

/// Presents one explicit start action and reports the result of the installed test extension.
@main
@MainActor
final class SmokeAppDelegate: UIResponder, UIApplicationDelegate {
    var window: UIWindow?
    private let status_ = UILabel()

    func application(
        _ application: UIApplication,
        didFinishLaunchingWithOptions options: [UIApplication.LaunchOptionsKey: Any]? = nil
    ) -> Bool {
        let controller = UIViewController()
        controller.view.backgroundColor = .systemBackground
        status_.numberOfLines = 0
        status_.text = "Run the VPN authorization and packet test."
        let run = UIButton(type: .system)
        run.setTitle("Run VPN test", for: .normal)
        run.addTarget(self, action: #selector(Start(_:)), for: .touchUpInside)
        let layout = UIStackView(arrangedSubviews: [status_, run])
        layout.axis = .vertical
        layout.spacing = 16
        layout.translatesAutoresizingMaskIntoConstraints = false
        controller.view.addSubview(layout)
        let safeArea = controller.view.safeAreaLayoutGuide
        NSLayoutConstraint.activate([
            layout.leadingAnchor.constraint(equalTo: safeArea.leadingAnchor, constant: 20),
            layout.trailingAnchor.constraint(equalTo: safeArea.trailingAnchor, constant: -20),
            layout.centerYAnchor.constraint(equalTo: safeArea.centerYAnchor),
        ])

        let window = UIWindow(frame: UIScreen.main.bounds)
        window.rootViewController = controller
        self.window = window
        window.makeKeyAndVisible()
        return true
    }

    /// Start and remove the application-owned VPN configuration after the test.
    @objc private func Start(_ button: UIButton) {
        guard let appID = Bundle.main.bundleIdentifier else { return }
        status_.text = "Waiting for the system VPN configuration."
        button.isEnabled = false
        Task {
            defer { button.isEnabled = true }
            do {
                let vpn = try await VpnSmokeProfile.Start(providerBundleID: appID + ".packet-tunnel")
                var result = "PASS VPN authorization, UDP reply and cleanup"
                do {
                    try await vpn.WaitUntilConnected()
                    try await VpnSmokeProfile.VerifyUdp()
                } catch {
                    let failure = error as NSError
                    result = "Packet test failed [\(failure.domain):\(failure.code)] \(failure.localizedDescription)"
                }
                do {
                    try await vpn.Stop()
                } catch {
                    let failure = error as NSError
                    result = "\(result.replacingOccurrences(of: "PASS ", with: ""))\nCleanup failed [\(failure.domain):\(failure.code)] \(failure.localizedDescription)"
                }
                status_.text = result
                NSLog("XOS VPN %@", result)
            } catch {
                let failure = error as NSError
                status_.text = "VPN start failed [\(failure.domain):\(failure.code)] \(failure.localizedDescription)"
                NSLog("XOS VPN %@", status_.text ?? "VPN start failed")
            }
        }
    }
}
