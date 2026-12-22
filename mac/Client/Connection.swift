import AppKit
import Combine

enum Stage: String, Decodable, CaseIterable {
    case idle, registering, checking, signin, approval, signature, permission, admin, offline, retry, unknown, unavailable, preparing, modelError, ready

    var beforeSignIn: Bool { self == .idle || self == .registering }

    var registration: URL? {
        beforeSignIn ? URL(string: "https://login.tailscale.com/start") : nil
    }

    var helpKey: String {
        switch self {
        case .idle, .registering, .signin: return "startHelp"
        case .signature: return "signatureHelp"
        case .approval: return "approvalHelp"
        case .permission: return "permissionHelp"
        default: return "about"
        }
    }

    var action: String {
        switch self {
        case .idle, .registering: return "login"
        case .signin: return "browser"
        case .permission: return "allow"
        case .ready: return "nextUSB"
        case .checking, .preparing: return "cancel"
        case .signature, .approval: return "machines"
        case .admin, .unknown: return "refresh"
        default: return "again"
        }
    }
}

enum PetDelivery: String, Decodable {
    case waiting, delivered

    var message: String { self == .delivered ? "petDone" : "petWaiting" }
}

enum WatchContact: String, Decodable { case unknown, recent, silent }

enum WatchUpdate: String, Decodable, CaseIterable {
    case watchConnecting, watchUpdating, watchRestarting, watchUpdated, watchUnconfirmed
    case watchOffline, watchBusy, watchCharge, watchFailed, watchCurrent

    var active: Bool { self == .watchConnecting || self == .watchUpdating || self == .watchRestarting }
    var retry: Bool { self == .watchOffline || self == .watchFailed }
}

struct Update: Decodable {
    var offer: UInt32?
    var watchUpdate: WatchUpdate?
    let state: Stage
    var watch: WatchContact?
    var link: String?
    var pet: PetDelivery?
    var percent: Int?

    var browserURL: URL? {
        if state == .signature || state == .approval {
            return URL(string: "https://console.tailscale.com/admin/machines")
        }
        guard state == .signin || state == .permission,
              let link, let url = URL(string: link), url.scheme == "https",
              url.host == "login.tailscale.com", url.user == nil, url.password == nil,
              url.port == nil, !url.path.isEmpty else { return nil }
        return url
    }
}

@MainActor
final class Connection: ObservableObject {
    @Published private(set) var petDelivery: PetDelivery?
    @Published private(set) var percent = 0
    @Published private(set) var watchOffer: UInt32?
    @Published private(set) var watchUpdate: WatchUpdate?
    @Published private(set) var watchContact: WatchContact = .unknown
    @Published private(set) var stage: Stage = .idle {
        didSet { if stage != oldValue { onStage?(stage) } }
    }
    var onStage: ((Stage) -> Void)?
    private var reachable = true
    @Published private(set) var waitingForBrowser = false
    private var process: Process?
    private var input: Pipe?
    private var actionURL: URL?
    private var openLogin = false
    private var run = UUID()
    private var timeout: Task<Void, Never>?
    private let defaults: UserDefaults
    private let resumeKey = "ResumeNetwork"
    private let openPage: (URL) -> Bool

    init(defaults: UserDefaults = .standard, openPage: @escaping (URL) -> Bool = { NSWorkspace.shared.open($0) }) {
        self.defaults = defaults
        self.openPage = openPage
    }

    var enabled: Bool { defaults.bool(forKey: resumeKey) }
    var wasStopped: Bool { defaults.object(forKey: resumeKey) != nil && !enabled }

    func reconnect() { start(openBrowser: false) }

    func resume() {
        if enabled { start(openBrowser: false) }
    }

    func connectivity(_ available: Bool) {
        guard reachable != available else { return }
        reachable = available
        guard enabled else { return }
        if !available && stage == .ready {
            watchContact = .unknown
        watchOffer = nil
        watchUpdate = nil
            stage = .offline
        } else if available && stage == .offline {
            refresh()
        }
    }


    func register(openPage: (URL) -> Bool) {
        guard let page = stage.registration, openPage(page) else { return }
        // Creating an account in the browser does not enroll this Mac.
        stage = .registering
    }

    func perform() {
        switch stage {
        case .idle, .registering: start(openBrowser: true)
        case .signin, .permission, .signature, .approval:
            if waitingForBrowser { refresh() } else { open() }
        case .checking, .preparing:
            // Cancelling setup goes back to sign-in. Only Stop is remembered.
            defaults.removeObject(forKey: resumeKey)
            shutdown()
            stage = .idle
        case .ready: return
        case .unavailable: start(openBrowser: false)
        default: refresh()
        }
    }

    private func refresh() {
        guard let input, process?.isRunning == true else { start(openBrowser: false); return }
        waitingForBrowser = false
        waitForStatus()
        do { try input.fileHandleForWriting.write(contentsOf: Data("refresh\n".utf8)) }
        catch { failed() }
    }

    func installWatch(_ build: UInt32) {
        guard build > 0, stage == .ready, watchContact == .recent, watchOffer == build,
              let input, process?.isRunning == true else { return }
        watchOffer = nil
        watchUpdate = .watchConnecting
        do { try input.fileHandleForWriting.write(contentsOf: Data("install-watch \(build)\n".utf8)) }
        catch { watchUpdate = .watchUnconfirmed }
    }

    func stop() {
        defaults.set(false, forKey: resumeKey)
        shutdown()
        stage = .idle
    }

    func shutdown() {
        petDelivery = nil
        watchContact = .unknown
        watchOffer = nil
        watchUpdate = nil
        run = UUID()
        timeout?.cancel()
        try? input?.fileHandleForWriting.close()
        input = nil
        actionURL = nil
        waitingForBrowser = false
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
        guard let actionURL, openPage(actionURL) else { failed(); return }
        waitingForBrowser = true
    }

    func accept(_ update: Update) {
        if !reachable && update.state == .ready {
            timeout?.cancel()
            stage = .offline
            return
        }
        watchContact = update.state == .ready ? update.watch ?? .unknown : .unknown
        watchOffer = watchContact == .recent ? update.offer : nil
        let keepResult = update.watchUpdate.map { $0.active || $0 == .watchUnconfirmed || $0 == .watchOffline } ?? false
        watchUpdate = update.state == .ready && (watchContact == .recent || keepResult) ? update.watchUpdate : nil
        percent = max(0, min(100, update.percent ?? 0))
        petDelivery = update.state == .ready ? update.pet : nil
        if stage != update.state { waitingForBrowser = false }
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
