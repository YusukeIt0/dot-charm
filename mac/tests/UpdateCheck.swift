import AppKit
import CryptoKit

// Separate executable and bundle identifier. No production helpers or accounts.
@main @MainActor
struct UpdateCheck {
    static func main() throws {
        if CommandLine.arguments.contains("--fixture-key") {
            let key = Curve25519.Signing.PrivateKey()
            print(key.publicKey.rawRepresentation.base64EncodedString())
            print(key.rawRepresentation.base64EncodedString())
            return
        }
        let app = NSApplication.shared
        if Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String == "2" {
            guard UserDefaults.standard.bool(forKey: "ConnectionStopped") else { exit(7) }
            let marker = Bundle.main.bundleURL.deletingLastPathComponent().appendingPathComponent("relaunched")
            try Data("ok".utf8).write(to: marker)
            return
        }
        Task {
            do { try await check() } catch { exit(8) }
            exit(0)
        }
        app.run()
    }

    static func check() async throws {
        let updates = MacUpdates()
        updates.start()
        guard updates.configured else { print("Could not start Sparkle"); exit(2) }
        let scenario = CommandLine.arguments[1]
        if scenario == "upgrade" {
            UserDefaults.standard.set(true, forKey: "ConnectionStopped")
        }
        if scenario != "background" { updates.check() }
        for _ in 0..<150 {
            try await Task.sleep(for: .milliseconds(100))
            if scenario == "background" {
                if updates.available && updates.panel == nil { print("badge"); return }
                continue
            }
            switch updates.panel {
            case .offer(let version):
                guard version == "2.0", updates.available else { exit(3) }
                if scenario == "cancel" {
                    updates.close()
                    updates.install()
                    guard updates.panel == nil else { exit(4) }
                    print("cancelled")
                    return
                }
                print("confirmed")
                fflush(stdout)
                updates.install()
                updates.close()
                guard updates.panel == .installing else { exit(5) }
            case .failed: print("failed"); return
            case .current: print("current"); return
            case .incompatible: print("incompatible"); return
            case .checking, .installing, nil: break
            }
        }
        print("Timeout for \(scenario)")
        exit(6)
    }
}
