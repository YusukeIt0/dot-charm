import Foundation
import Combine
import Security

struct DotCredentials: Codable, Sendable {
    let tunnelID: String
    let apiKey: String

    static func validID(_ value: String) -> Bool {
        value.range(of: #"\Atunnel_[A-Za-z0-9_-]{16,128}\z"#, options: .regularExpression) != nil
    }

    static func validKey(_ value: String) -> Bool {
        value.range(of: #"\Ask-[A-Za-z0-9_-]{20,1000}\z"#, options: .regularExpression) != nil
            && !value.hasPrefix("sk-admin-")
    }
}

protocol DotStore: Sendable {
    func load() throws -> DotCredentials?
    func save(_ pair: DotCredentials, replacing: Bool) throws
}

// Keep both values in one Keychain item. Never delete a working pair before an update.
struct DotKeychain: DotStore {
    enum Failure: Error { case unavailable }
    let service: String
    init(service: String = "app.tripsurf.dotcharm.mac.openai") { self.service = service }

    private var query: [String: Any] {
        [kSecClass as String: kSecClassGenericPassword,
         kSecAttrService as String: service, kSecAttrAccount as String: "private-tunnel",
         kSecAttrSynchronizable as String: false]
    }

    func load() throws -> DotCredentials? {
        var request = query
        request[kSecReturnData as String] = true
        request[kSecMatchLimit as String] = kSecMatchLimitOne
        var result: CFTypeRef?
        let status = SecItemCopyMatching(request as CFDictionary, &result)
        if status == errSecItemNotFound { return nil }
        guard status == errSecSuccess, let data = result as? Data else { throw Failure.unavailable }
        let pair = try JSONDecoder().decode(DotCredentials.self, from: data)
        guard DotCredentials.validID(pair.tunnelID), DotCredentials.validKey(pair.apiKey) else {
            throw Failure.unavailable
        }
        return pair
    }

    func save(_ pair: DotCredentials, replacing: Bool) throws {
        guard DotCredentials.validID(pair.tunnelID), DotCredentials.validKey(pair.apiKey) else {
            throw Failure.unavailable
        }
        let data = try JSONEncoder().encode(pair)
        let status: OSStatus
        if replacing {
            status = SecItemUpdate(query as CFDictionary, [kSecValueData as String: data] as CFDictionary)
        } else {
            var item = query
            item[kSecValueData as String] = data
            item[kSecAttrLabel as String] = "Dot charm – OpenAI"
            item[kSecAttrAccessible as String] = kSecAttrAccessibleWhenUnlockedThisDeviceOnly
            status = SecItemAdd(item as CFDictionary, nil)
        }
        guard status == errSecSuccess else { throw Failure.unavailable }
    }
}

enum DotStep: CaseIterable {
    case loading, tunnel, key, saving, saved, locked

    var help: String? {
        switch self {
        case .tunnel: return "dotIDHelp"
        case .key: return "dotKeyHelp"
        default: return nil
        }
    }

    var url: URL? {
        switch self {
        case .tunnel: return URL(string: "https://platform.openai.com/settings/organization/tunnels")
        case .key: return URL(string: "https://platform.openai.com/settings/organization/api-keys")
        default: return nil
        }
    }
}

@MainActor
final class DotForm: ObservableObject {
    @Published private(set) var step: DotStep = .loading
    @Published var input = "" {
        didSet { if input != oldValue { issue = nil } }
    }
    @Published private(set) var issue: String?
    let session: DotSession
    private let store: any DotStore
    private var savedID: String?
    private var draftID = ""
    private var revision = UUID()
    var onSaved: (() -> Void)?
    var saving: Bool { step == .saving }


    init(store: any DotStore = DotKeychain(), status: DotStatus = .idle) {
        self.store = store
        session = DotSession(status: status)
    }

    func clear() {
        revision = UUID()
        input = ""
        draftID = ""
        savedID = nil
        issue = nil
        step = .loading
    }

    func open() async {
        clear()
        let current = revision
        do {
            let existing = try await Task.detached { [store] in try store.load()?.tunnelID }.value
            guard current == revision, !Task.isCancelled else { return }
            savedID = existing
            step = existing == nil ? .tunnel : .saved
        } catch {
            if current == revision && !Task.isCancelled { step = .locked }
        }
    }

    func openPage(_ open: (URL) -> Bool) {
        guard let url = step.url else { return }
        issue = open(url) ? nil : "dotPageError"
    }

    private var trimmed: String { input.trimmingCharacters(in: .whitespacesAndNewlines) }

    func paste(_ value: String?) {
        guard step == .tunnel || step == .key else { return }
        let value = (value ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        guard step == .tunnel ? DotCredentials.validID(value) : DotCredentials.validKey(value) else {
            input = ""
            issue = step == .tunnel ? "dotBadID" : "dotBadKey"
            return
        }
        input = value
        issue = nil
    }

    func connect() async {
        guard step == .saved else { return }
        await session.start(store: store)
    }

    // The plugin form needs only the ID. Never read the key for a clipboard action.
    @discardableResult
    func copyTunnelID(_ copy: (String) -> Bool) -> Bool {
        guard step == .saved, session.status == .plugin else { return false }
        guard let savedID, DotCredentials.validID(savedID), copy(savedID) else {
            issue = "dotCopyError"
            return false
        }
        issue = nil
        return true
    }

    func openPlugins(copy: (String) -> Bool, open: (URL) -> Bool) {
        guard copyTunnelID(copy) else { return }
        session.showPlugins(open)
    }

    func edit(keyOnly: Bool = false) {
        guard step == .saved, let savedID else { return }
        if !session.status.active && session.status != .keyRejected { session.stop() }
        if keyOnly {
            draftID = savedID
            input = ""
            issue = nil
            step = .key
            return
        }
        input = savedID
        issue = nil
        step = .tunnel
    }

    func back(_ leave: () -> Void) {
        if step == .saving || step == .loading { return }
        issue = nil
        input = ""
        if step == .key {
            input = draftID
            step = .tunnel
        } else if step == .tunnel && savedID != nil {
            step = .saved
        } else {
            clear()
            leave()
        }
    }

    func advance() async {
        if step == .tunnel {
            guard DotCredentials.validID(trimmed) else { issue = "dotBadID"; return }
            draftID = trimmed
            input = ""
            issue = nil
            step = .key
            return
        }
        guard step == .key else { return }
        guard DotCredentials.validKey(trimmed) else { issue = "dotBadKey"; return }
        let pair = DotCredentials(tunnelID: draftID, apiKey: trimmed)
        let current = revision, replacing = savedID != nil
        step = .saving
        issue = nil
        do {
            try await Task.detached { [store] in try store.save(pair, replacing: replacing) }.value
            guard current == revision else { return }
            savedID = draftID
            draftID = ""
            input = ""
            step = .saved
            onSaved?()
        } catch {
            guard current == revision else { return }
            issue = "dotSaveError"
            step = .key
        }
    }
}
