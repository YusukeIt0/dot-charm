import Foundation
import Combine
import Darwin

// Only fixed status messages may cross the helper's output pipe.
enum DotSignal: String {
    case setup, waiting, confirmed, enableVoice, keyRejected, fetchPet, petWaiting, petDone, petSame, petFailed

    // FileHandle.bytes can serialize reads behind the idle network helper.
    // Give this pipe its own reader. Only complete, known lines reach the UI.
    static func stream(from handle: FileHandle) -> AsyncStream<DotSignal> {
        AsyncStream { continuation in
            DispatchQueue.global(qos: .userInitiated).async {
                defer {
                    try? handle.close()
                    continuation.finish()
                }
                var line = Data()
                var buffer = [UInt8](repeating: 0, count: 256)
                while true {
                    let count = Darwin.read(handle.fileDescriptor, &buffer, buffer.count)
                    if count < 0 && errno == EINTR { continue }
                    guard count > 0 else { return }
                    for byte in buffer.prefix(count) {
                        if byte == 10 {
                            guard let signal = DotSignal(rawValue: String(decoding: line, as: UTF8.self))
                            else { return }
                            if case .terminated = continuation.yield(signal) { return }
                            line.removeAll(keepingCapacity: true)
                        } else {
                            guard line.count < 16 else { return }
                            line.append(byte)
                        }
                    }
                }
            }
        }
    }
}
enum DotStatus: String, CaseIterable {
    case idle = "dotSaved", starting = "dotStarting", plugin = "dotPlugin"
    case enableVoice = "enableVoice"
    case request = "dotRequest", waiting = "dotWaiting", confirmed = "dotConfirmed", failed = "dotFailed"

    case keyRejected = "keyRejected"

    var active: Bool { self != .idle && self != .failed && self != .keyRejected }

    func receiving(_ signal: DotSignal) -> Self {
        if active && signal == .keyRejected { return .keyRejected }
        switch (self, signal) {
        case (.starting, .setup), (.waiting, .setup), (.confirmed, .setup), (.enableVoice, .setup): return .plugin
        case (.starting, .waiting), (.plugin, .waiting), (.request, .waiting): return .waiting
        case (.waiting, .enableVoice): return .enableVoice
        case (.waiting, .confirmed): return .confirmed
        default: return .failed
        }
    }
}

enum PetSync: CaseIterable {
    case confirm, checking, waiting, done, same, failed
}

@MainActor
final class DotSession: ObservableObject {
    @Published private(set) var status: DotStatus {
        didSet { if oldValue != status { onStatus?(status) } }
    }
    @Published private(set) var petSync: PetSync = .confirm

    // Ignore an older watch acknowledgement already queued in the pipe
    // until the helper has consumed the new request.
    private var awaitingPetStart = false
    func syncPet() {
        guard status == .confirmed, petSync != .checking else { return }
        guard let input else { petSync = .failed; return }
        petSync = .checking
        awaitingPetStart = true
        do { try input.fileHandleForWriting.write(contentsOf: Data("refresh-pet\n".utf8)) }
        catch { awaitingPetStart = false; petSync = .failed }
    }

    func resetPetResult() {
        if [.done, .same, .failed].contains(petSync) { petSync = .confirm }
    }

    var onStatus: ((DotStatus) -> Void)?
    @Published private(set) var opened = false
    @Published private(set) var copied = false
    static let plugins = URL(string: "https://chatgpt.com/plugins")!
    private var process: Process?
    private var input: Pipe?
    private var generation = UUID()
    private var watchdog: Task<Void, Never>?

    init(status: DotStatus = .idle) {
        self.status = status
    }

    func stop() {
        generation = UUID()
        watchdog?.cancel()
        try? input?.fileHandleForWriting.close()
        input = nil
        if let process, process.isRunning { process.terminate() }
        process = nil
        awaitingPetStart = false
        petSync = .confirm
        status = .idle
        opened = false
        copied = false
    }

    private func fail() {
        stop()
        status = .failed
    }

    func start(store: any DotStore) async {
        guard !status.active else { return }
        stop()
        status = .starting
        let current = generation
        do {
            let pair = try await Task.detached { try store.load() }.value
            guard generation == current else { return }
            guard let pair, DotCredentials.validID(pair.tunnelID), DotCredentials.validKey(pair.apiKey) else {
                fail()
                return
            }
            var data = try JSONEncoder().encode(pair)
            data.append(10)
            let helper = Process()
            let inbox = Pipe(), output = Pipe()
            helper.executableURL = Bundle.main.bundleURL.appendingPathComponent("Contents/Helpers/charm-dot")
            helper.environment = ["HOME": NSHomeDirectory(), "PATH": "/usr/bin:/bin", "TMPDIR": NSTemporaryDirectory()]
            helper.environment?["CHARM_RESULT_PENDING"] = MacLanguage.bundle.localizedString(
                forKey: "resultPending", value: nil, table: nil)
            helper.environment?["CHARM_RESULT_UNKNOWN"] = MacLanguage.bundle.localizedString(
                forKey: "resultUnknown", value: nil, table: nil)
            helper.standardInput = inbox
            helper.standardOutput = output
            helper.standardError = FileHandle.nullDevice
            try helper.run()
            process = helper
            input = inbox
            try inbox.fileHandleForWriting.write(contentsOf: data)
            watchdog = Task { [weak self] in
                try? await Task.sleep(nanoseconds: 65_000_000_000)
                if !Task.isCancelled, self?.generation == current, self?.status == .starting { self?.fail() }
            }
            let signals = DotSignal.stream(from: output.fileHandleForReading)
            Task { [weak self] in
                for await signal in signals {
                    guard let self, self.generation == current else { return }
                    self.receive(signal)
                }
                if self?.generation == current { self?.fail() }
            }
        } catch {
            if current == generation { fail() }
        }
    }

    func receive(_ signal: DotSignal) {
        switch signal {
        case .fetchPet:
            awaitingPetStart = false
            return
        case .petWaiting, .petDone, .petSame, .petFailed:
            guard !awaitingPetStart, status == .confirmed, petSync == .checking || petSync == .waiting else { return }
            switch signal {
            case .petWaiting: petSync = .waiting
            case .petDone: petSync = .done
            case .petSame: petSync = .same
            default: petSync = .failed
            }
            return
        default: break
        }
        let next = status.receiving(signal)
        if next != .confirmed { petSync = .confirm }
        guard next != .failed else { fail(); return }
        if next == .keyRejected {
            stop()
            status = next
            return
        }
        watchdog?.cancel()
        if next == .plugin { opened = false; copied = false }
        status = next
    }

    func showPlugins(_ open: (URL) -> Bool) {
        guard status == .plugin else { return }
        if open(Self.plugins) { opened = true } else { fail() }
    }

    func request() {
        if status == .plugin { status = .request }
    }

    func copyRequest(_ copy: () -> Bool) {
        if status == .request || status == .enableVoice { copied = copy() }
    }

    func back() {
        if status == .request {
            status = .plugin
            copied = false
        } else {
            stop()
        }
    }
}
