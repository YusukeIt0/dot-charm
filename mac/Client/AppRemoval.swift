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
        guard Self.installed(app, applications: folders),
              app.resolvingSymlinksInPath().path == app.standardizedFileURL.path,
              Bundle.main.bundleIdentifier == "app.tripsurf.dotcharm.mac",
              let identifier,
              let current = try app.resourceValues(forKeys: [.fileResourceIdentifierKey]).fileResourceIdentifier,
              identifier.isEqual(current) else { throw CocoaError(.fileWriteNoPermission) }
        try FileManager.default.trashItem(at: app, resultingItemURL: nil)
    }
}
