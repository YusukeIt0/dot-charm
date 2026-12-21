import AppKit
import Combine
import IOKit

enum MacLanguage {
    // Deliberately use the first preference only, even if a later one is supported.
    static func select(_ preferences: [String]) -> String {
        guard let first = preferences.first else { return "en" }
        let language = Locale.Language(identifier: first)
        switch language.languageCode?.identifier {
        case "zh":
            switch language.script?.identifier {
            case "Hant": return "zh-Hant"
            case "Hans": return "zh-Hans"
            default: return "en"
            }
        case let code? where ["ja", "en", "ko", "fr", "de", "it", "es"].contains(code):
            return code
        default: return "en"
        }
    }

    static let current = select(Locale.preferredLanguages)
    static let bundle: Bundle = {
        for name in [current, "en"] {
            if let path = Bundle.main.url(forResource: name, withExtension: "lproj"),
               let bundle = Bundle(url: path) { return bundle }
        }
        return .main
    }()
}

enum Tailscale {
    static let apps = ["io.tailscale.ipn.macsys", "io.tailscale.ipn.macos"]
    static let daemons = ["/opt/homebrew/bin/tailscaled", "/usr/local/bin/tailscaled",
                          "/opt/homebrew/sbin/tailscaled", "/usr/local/sbin/tailscaled"]

    // Presence is a hint for sign-in, never proof of enrollment or permission.
    static func installed(application: (String) -> Bool, executable: (String) -> Bool) -> Bool {
        apps.contains(where: application) || daemons.contains(where: executable)
    }

    @MainActor static func discover() -> Bool {
        let files = FileManager.default
        return installed(application: { id in
            guard let url = NSWorkspace.shared.urlForApplication(withBundleIdentifier: id) else { return false }
            return files.fileExists(atPath: url.path)
        }, executable: files.isExecutableFile(atPath:))
    }
}

struct USBPort: Equatable {
    let path: String
    let entry: UInt64

    static func connected() -> [USBPort] {
        var iterator: io_iterator_t = 0
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOSerialBSDClient"),
                                           &iterator) == KERN_SUCCESS else { return [] }
        defer { IOObjectRelease(iterator) }
        var ports: [USBPort] = []
        while true {
            let service = IOIteratorNext(iterator)
            if service == 0 { break }
            defer { IOObjectRelease(service) }
            func property(_ name: String) -> Any? {
                IORegistryEntrySearchCFProperty(service, kIOServicePlane, name as CFString,
                    kCFAllocatorDefault, UInt32(kIORegistryIterateRecursively | kIORegistryIterateParents))
            }
            var id: UInt64 = 0
            guard let device = property("IOCalloutDevice") as? String, device.hasPrefix("/dev/cu.usbmodem"),
                  property("idVendor") as? Int == 0x303a, property("idProduct") as? Int == 0x1001,
                  IORegistryEntryGetRegistryEntryID(service, &id) == KERN_SUCCESS else { continue }
            ports.append(USBPort(path: device, entry: id))
        }
        return ports
    }
}

enum WatchStage: String, Decodable, CaseIterable {
    case unplugged, multiple, detected, inspecting, install, blank, update, current, needsNetwork
    case writing, installed, unsupported, usbRetry, recover, restoring, restored

    static func detect(_ count: Int) -> WatchStage {
        count == 0 ? .unplugged : count == 1 ? .detected : .multiple
    }

    var busy: Bool { self == .inspecting || self == .writing || self == .restoring }
    var verified: Bool { self == .current || self == .installed }
    func onOpen(fromMenu: Bool) -> WatchStage {
        fromMenu && verified ? .detected : self
    }
    var button: String? { operation?.label }
    var operation: (label: String, command: String)? {
        switch self {
        case .detected, .restored, .needsNetwork: return ("inspectUSB", "inspect")
        case .usbRetry: return ("again", "inspect")
        case .install, .blank: return ("installUSB", rawValue)
        case .update: return ("updateUSB", rawValue)
        case .recover: return ("restoreUSB", rawValue)
        default: return nil
        }
    }
}

private struct Reply: Decodable {
    let State: WatchStage
    let Selection: String
}

enum SetupPage: Int {
    case network = 1, watch, dot, wifi, home, settings, welcome, interrupted, stopped, uninstall

    var wizard: Bool { [.network, .watch, .dot, .wifi].contains(self) }
    var step: Int { self == .wifi ? 2 : rawValue }
}

@MainActor
final class Setup: ObservableObject {
    @Published private(set) var page: SetupPage = .network
    @Published private(set) var tailscale = false
    @Published private(set) var watch: WatchStage = .unplugged
    private var target: USBPort?
    private var selection = ""
    private var timer: AnyCancellable?

    // A return visit must not require another USB inspection or a watch restart.
    private let defaults: UserDefaults
    private static let dotStarted = "DotSetupStarted"
    private static let enabled = "ResumeDot"
    private static let paired = "WatchSetupVerified"
    private static let stopped = "ConnectionStopped"
    var enabled: Bool { defaults.bool(forKey: Self.enabled) }
    var stopped: Bool { defaults.bool(forKey: Self.stopped) }
    var paired: Bool { defaults.bool(forKey: Self.paired) || defaults.bool(forKey: Self.dotStarted) }
    private(set) var editing = false
    private(set) var maintenance = false
    private var pending: Task<Void, Never>?
    private weak var network: Connection?
    private var ready: Bool { network?.stage == .ready && !stopped }

    init(defaults: UserDefaults = .standard) { self.defaults = defaults }

    var canResumeDot: Bool { defaults.bool(forKey: Self.dotStarted) && !watch.busy }

    // The network and Dot have independent lifetimes. Only a fresh, voice-enabled
    // reply allows automatic Dot startup. A prior wizard visit is a bookmark.
    func bind(_ network: Connection, _ dot: DotForm) {
        self.network = network
        network.onStage = { [weak self, weak dot] stage in
            if let dot { self?.networkChanged(stage, dot) }
        }
        dot.session.onStatus = { [weak self, weak dot, weak network] status in
            guard let self, let dot, network?.stage == .ready, !self.stopped else { return }
            self.statusChanged(status, dot)
        }
        dot.onSaved = { [weak self, weak dot, weak network] in
            guard let self, let dot else { return }
            self.editing = false
            // A replacement does not inherit the previous tunnel's consent.
            self.defaults.set(false, forKey: Self.enabled)
            dot.session.stop()
            guard !self.stopped else { return }
            guard network?.stage == .ready else {
                self.page = .network
                return
            }
            self.openDot(dot, connect: true)
        }
        if stopped || (paired && network.wasStopped) {
            defaults.set(true, forKey: Self.stopped)
            page = .stopped
        } else if enabled && network.enabled {
            page = .home
        }
    }

    func networkChanged(_ stage: Stage, _ dot: DotForm) {
        // USB progress and the unplug warning own the window until completion.
        guard !watch.busy else { return }
        // First-time entry is local, too. Keep the open form and its in-memory
        // draft on both loss and restoration of the relay connection.
        if page == .dot && (dot.step == .tunnel || dot.step == .key) { return }
        if stage != .ready {
            // A local settings edit can finish reading even if the network drops.
            if !editing { pending?.cancel() }
            // Dot uses its own transport. A transient relay outage must not
            // restart a live session and send another check to the conversation.
            if !editing && !dot.saving && !dot.session.status.active { dot.clear() }
            if !maintenance && !editing && !dot.saving && !stopped && page != .uninstall && page != .settings {
                page = enabled && [.offline, .checking].contains(stage) ? .home : .network
            }
            return
        }
        guard !stopped, !editing, !dot.saving else { return }
        let foreground = !maintenance && page != .settings && page != .uninstall
        let status = dot.session.status
        if paired && (status.active || status == .keyRejected) {
            // A reply or an expired subscription may have arrived while offline.
            if foreground { page = enabled ? .home : .dot }
            if page == .dot && dot.step == .loading { openDot(dot, connect: false) }
            statusChanged(status, dot)
        } else if enabled {
            if foreground { page = .home }
            openDot(dot, connect: true)
        } else if foreground && page == .network {
            page = paired ? .interrupted : .watch
        }
    }

    func statusChanged(_ status: DotStatus, _ dot: DotForm) {
        if status == .confirmed {
            let first = !enabled
            defaults.set(true, forKey: Self.enabled)
            if page == .dot && !editing { page = first ? .welcome : .home }
        } else if (page == .home || page == .welcome) &&
                    [.request, .enableVoice, .plugin, .keyRejected, .failed].contains(status) {
            page = .dot
            // Leaving the editor discards its draft. Restore the saved form
            // before showing an expired subscription or a replacement key.
            if dot.step == .loading { openDot(dot, connect: false) }
            if status == .plugin && enabled { dot.session.request() }
        }
    }

    func performNetwork(_ network: Connection, _ dot: DotForm) {
        switch network.stage {
        case .ready:
            if paired { continueSetup(dot) } else { showWatch() }
        case .checking, .preparing:
            if enabled { stop(network, dot) }
            else {
                pending?.cancel()
                dot.session.stop()
                network.perform()
            }
        default:
            network.perform()
        }
    }

    func startOverNetwork(_ network: Connection) {
        defaults.set(false, forKey: Self.stopped)
        page = enabled ? .home : .network
        network.reconnect()
    }

    func stop(_ network: Connection, _ dot: DotForm) {
        guard !watch.busy, !dot.saving else { return }
        pending?.cancel()
        defaults.set(true, forKey: Self.stopped)
        maintenance = false
        editing = false
        dot.clear()
        dot.session.stop()
        network.stop()
        page = .stopped
    }

    func openDot(_ dot: DotForm, connect: Bool, edit: Bool = false) {
        guard ready, canResumeDot, !dot.saving else { return }
        pending?.cancel()
        editing = edit
        if !connect || edit { page = .dot }
        pending = Task { [weak self] in
            guard !Task.isCancelled else { return }
            await dot.open()
            guard let self, !Task.isCancelled, !self.stopped else { return }
            if edit { dot.edit(); return }
            guard self.ready else { return }
            if connect && dot.step == .saved { await dot.connect() }
            else if self.page == .home || self.page == .welcome { self.page = .dot }
        }
    }

    static func statusLabel(_ stage: Stage, _ dot: DotStatus, stopped: Bool) -> String {
        if stopped { return "stopped" }
        if stage == .offline { return "offline" }
        if stage == .ready && dot == .confirmed { return "connected" }
        if stage == .ready && ![.starting, .waiting].contains(dot) { return "notConnected" }
        return [.checking, .preparing, .ready].contains(stage) ? "checking" : "notConnected"
    }

    private func leaveDotEntry(_ dot: DotForm) {
        guard page == .dot, !dot.saving else { return }
        // Key replacement can start outside the settings editor.
        if editing || dot.step != .saved {
            pending?.cancel()
            dot.clear()
        }
        editing = false
    }

    func dismiss(_ stage: Stage, _ dot: DotForm) {
        guard !watch.busy, !dot.saving else { return }
        leaveDotEntry(dot)
        if !page.wizard || page == .dot || maintenance {
            returnToMain(stage, dot)
        }
    }

    func showSettings(_ dot: DotForm) {
        guard !watch.busy, !dot.saving, page != .settings, page != .uninstall else { return }
        leaveDotEntry(dot)
        page = .settings
    }

    func leaveForUSB(_ dot: DotForm) {
        guard !dot.saving, !watch.busy else { return }
        leaveDotEntry(dot)
        showWatch(fromMenu: true)
    }

    func showUninstall() { if page == .settings { page = .uninstall } }
    func cancelUninstall() { if page == .uninstall { page = .settings } }

    func returnToMain(_ stage: Stage, _ dot: DotForm) {
        guard !watch.busy, !dot.saving else { return }
        maintenance = false
        if editing {
            pending?.cancel()
            dot.clear()
            editing = false
        }
        if stopped { page = .stopped }
        else if stage == .ready && !enabled && dot.session.status.active {
            page = .dot
            if dot.step == .loading { openDot(dot, connect: false) }
        }
        else if enabled && stage == .ready {
            if [.starting, .waiting, .confirmed].contains(dot.session.status) { page = .home }
            else {
                page = .dot
                if dot.step == .loading { openDot(dot, connect: false) }
            }
        } else if enabled && [.offline, .checking].contains(stage) { page = .home }
        else if stage == .ready { page = paired ? .interrupted : .watch }
        else { page = .network }
    }

    func showWiFi() {
        guard ready else {
            if page == .dot && !stopped { showNetwork() }
            return
        }
        guard watch.verified || paired else { return }
        defaults.set(true, forKey: Self.paired)
        maintenance = false
        page = .wifi
    }

    func continueSetup(_ dot: DotForm) {
        if !canResumeDot { showWiFi(); return }
        showDot()
        openDot(dot, connect: true)
    }

    func showDot() {
        guard ready, (page == .wifi && paired) || watch.verified || canResumeDot else { return }
        defaults.set(true, forKey: Self.dotStarted)
        page = .dot
    }

    func showWatch(fromMenu: Bool = false) {
        // A deliberate menu visit offers a fresh Check. Back keeps the previous result.
        if fromMenu { maintenance = page == .settings || enabled || stopped }
        let next = watch.onOpen(fromMenu: fromMenu)
        if next != watch {
            selection = ""
            watch = next
        }
        page = .watch
    }

    func showNetwork() {
        if !watch.busy { maintenance = false; page = .network }
    }

    func start() {
        poll()
        timer = Timer.publish(every: 2, on: .main, in: .common).autoconnect().sink { [weak self] _ in
            self?.poll()
        }
    }

    private func poll() {
        let found = Tailscale.discover()
        if tailscale != found { tailscale = found }
        guard !watch.busy else { return }
        let ports = USBPort.connected()
        let next = ports.count == 1 ? ports[0] : nil
        if next != target || next == nil && watch != .detect(ports.count) {
            selection = ""
            target = next
            watch = .detect(ports.count)
        }
    }

    func perform() {
        guard let action = watch.operation?.command, let port = target else { return }
        guard USBPort.connected() == [port] else { poll(); return }
        let beganReady = ready
        if action == "inspect" {
            // A previous check must never supply authority for a new write.
            selection = ""
            applyWatchStage(.inspecting, beganReady: beganReady)
        } else {
            guard !selection.isEmpty else { watch = .usbRetry; return }
            applyWatchStage(watch == .recover ? .restoring : .writing, beganReady: beganReady)
        }
        let token = selection
        Task {
            let answer = await Task.detached {
                Self.run(port: port.path, action: action, selection: token)
            }.value
            let ports = USBPort.connected()
            guard ports.count == 1, ports[0].path == port.path else {
                watch = .unplugged
                target = nil
                poll()
                return
            }
            target = ports[0]
            selection = answer?.Selection ?? ""
            applyWatchStage(answer?.State ?? .usbRetry, beganReady: beganReady)
        }
    }

    func applyWatchStage(_ result: WatchStage, beganReady: Bool) {
        watch = result
        guard watch.verified, !maintenance else { return }
        // An offline inspection cannot confirm enrollment with this Mac.
        guard beganReady && ready else {
            selection = ""
            watch = .detected
            if page == .watch && !ready { showNetwork() }
            return
        }
        if page == .watch { showWiFi() }
    }

    nonisolated private static func run(port: String, action: String, selection: String) -> Reply? {
        let process = Process()
        process.executableURL = Bundle.main.bundleURL.appendingPathComponent("Contents/Helpers/charm-watch")
        process.environment = ["HOME": NSHomeDirectory(), "PATH": "/usr/bin:/bin"]
        let input = Pipe(), output = Pipe()
        process.standardInput = input
        process.standardOutput = output
        process.standardError = FileHandle.nullDevice
        do {
            let payload = try JSONEncoder().encode(["Port": port, "Action": action, "Selection": selection,
                                                    "Language": MacLanguage.current])
            try process.run()
            try input.fileHandleForWriting.write(contentsOf: payload)
            try input.fileHandleForWriting.close()
            let response = output.fileHandleForReading.readDataToEndOfFile()
            process.waitUntilExit()
            guard process.terminationStatus == 0 else { return nil }
            return try JSONDecoder().decode(Reply.self, from: response)
        } catch { return nil }
    }
}
