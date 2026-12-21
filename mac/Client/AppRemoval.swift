import Foundation

// Recovery data, settings, model caches and Keychain entries are outside the
// application. Only the running installation may be moved to the Trash.
struct AppRemoval {
    private let app: URL
    private let identifier: (any NSCopying & NSObjectProtocol & NSSecureCoding)?

    init() {
        app = Bundle.main.bundleURL
        identifier = try? app.resourceValues(forKeys: [.fileResourceIdentifierKey]).fileResourceIdentifier
    }

    static func installed(_ url: URL, applications: [URL]) -> Bool {
        url.isFileURL && url.lastPathComponent == "Dot charm.app" &&
        applications.contains { url.standardizedFileURL.path == $0.appendingPathComponent("Dot charm.app").standardizedFileURL.path }
    }

    @MainActor func moveToTrash() throws {
        let folders = FileManager.default.urls(for: .applicationDirectory, in: [.userDomainMask, .localDomainMask])
        // A URL can cache file properties across an application replacement.
        let currentApp = URL(fileURLWithPath: app.path)
        guard Self.installed(currentApp, applications: folders),
              currentApp.resolvingSymlinksInPath().path == currentApp.standardizedFileURL.path,
              Bundle.main.bundleIdentifier == "app.tripsurf.dotcharm.mac",
              let identifier,
              let current = try currentApp.resourceValues(forKeys: [.fileResourceIdentifierKey]).fileResourceIdentifier,
              identifier.isEqual(current) else { throw CocoaError(.fileWriteNoPermission) }
        try FileManager.default.trashItem(at: currentApp, resultingItemURL: nil)
    }
}
