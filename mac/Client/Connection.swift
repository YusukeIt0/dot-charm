import AppKit
import Combine

enum Stage: String, Decodable, CaseIterable {
    case idle, checking, signin, approval, permission, admin, offline, retry, unavailable, ready

    var action: String {
        switch self {
        case .idle: return "login"
        case .signin: return "browser"
        case .permission: return "allow"
        case .ready: return "done"
        case .checking: return "cancel"
        case .approval, .admin: return "refresh"
        default: return "again"
        }
    }
}

struct Update: Decodable {
    let state: Stage
    var link: String?

    var browserURL: URL? {
        guard state == .signin || state == .permission,
              let link, let url = URL(string: link), url.scheme == "https",
              url.host == "login.tailscale.com", url.user == nil, url.password == nil,
              url.port == nil, !url.path.isEmpty else { return nil }
        return url
    }
}

@MainActor
final class Connection: ObservableObject {
    @Published private(set) var stage: Stage = .idle
    private var process: Process?
    private var input: Pipe?
    private var actionURL: URL?
    private var openLogin = false
    private var run = UUID()
    private var timeout: Task<Void, Never>?
    private let defaults = UserDefaults.standard
    private let resumeKey = "ResumeNetwork"

    func resume() {
        if defaults.bool(forKey: resumeKey) { start(openBrowser: false) }
    }

    func perform() {
        switch stage {
        case .idle: start(openBrowser: true)
        case .signin, .permission: open()
        case .checking: stop()
        case .ready: NSApp.keyWindow?.orderOut(nil)
        case .unavailable: start(openBrowser: false)
        default:
            guard let input, process?.isRunning == true else { start(openBrowser: false); return }
            waitForStatus()
            do { try input.fileHandleForWriting.write(contentsOf: Data("refresh\n".utf8)) }
            catch { failed() }
        }
    }

    func stop() {
        defaults.set(false, forKey: resumeKey)
        shutdown()
        stage = .idle
    }

    func shutdown() {
        run = UUID()
        timeout?.cancel()
        try? input?.fileHandleForWriting.close()
        input = nil
        actionURL = nil
        openLogin = false
        if let process, process.isRunning { process.terminate() }
        process = nil
    }

    private func waitForStatus() {
        stage = .checking
        timeout?.cancel()
        timeout = Task { [weak self] in
            try? await Task.sleep(nanoseconds: 45_000_000_000)
            if !Task.isCancelled, self?.stage == .checking { self?.failed() }
        }
    }

    private func failed() {
        shutdown()
        stage = .unavailable
    }

    private func open() {
        guard let actionURL, NSWorkspace.shared.open(actionURL) else { failed(); return }
    }

    private func accept(_ update: Update) {
        if update.state != .checking { timeout?.cancel() }
        actionURL = update.browserURL
        stage = update.state
        if stage == .signin || stage == .permission {
            guard actionURL != nil else { failed(); return }
            if stage == .signin && openLogin { openLogin = false; open() }
        }
        if stage != .checking { openLogin = false }
    }

    private func start(openBrowser: Bool) {
        shutdown()
        let id = run
        waitForStatus()
        let helper = Process()
        let inputPipe = Pipe(), outputPipe = Pipe()
        helper.executableURL = Bundle.main.bundleURL.appendingPathComponent("Contents/Helpers/charm-network")
        helper.environment = ["HOME": NSHomeDirectory(), "PATH": "/usr/bin:/bin",
                              "TMPDIR": NSTemporaryDirectory(), "TS_NO_LOGS_NO_SUPPORT": "true"]
        helper.standardInput = inputPipe
        helper.standardOutput = outputPipe
        helper.standardError = FileHandle.nullDevice
        do { try helper.run() } catch { failed(); return }
        input = inputPipe
        process = helper
        defaults.set(true, forKey: resumeKey)
        openLogin = openBrowser

        // A new launch invalidates every callback from the previous helper.
        Task { [weak self] in
            let handle = outputPipe.fileHandleForReading
            defer { try? handle.close() }
            do {
                for try await line in handle.bytes.lines {
                    guard let self, self.run == id else { return }
                    self.accept(try JSONDecoder().decode(Update.self, from: Data(line.utf8)))
                }
            } catch {}
            if self?.run == id { self?.failed() }
        }
    }
}
