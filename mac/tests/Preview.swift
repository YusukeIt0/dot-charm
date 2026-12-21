import SwiftUI

private struct PreviewStore: DotStore {
    let locked: Bool
    func load() throws -> DotCredentials? {
        if locked { throw DotKeychain.Failure.unavailable }
        return nil
    }
    func save(_ pair: DotCredentials, replacing: Bool) throws {}
}

// Render the actual panel without launching the network helper.
@main @MainActor
struct Preview {
    static func main() async throws {
        let app = NSApplication.shared
        let folder = URL(fileURLWithPath: CommandLine.arguments[1])
        app.applicationIconImage = NSImage(contentsOf: folder.appendingPathComponent("AppIcon.icns"))
        let connectionCases = DotStatus.allCases.map { ("dot-" + $0.rawValue, Stage.ready, true, WatchStage.current) }
        let cases = Stage.allCases.map { ($0.rawValue, $0, false, WatchStage.unplugged) }
            + WatchStage.allCases.map { ("usb-" + $0.rawValue, Stage.idle, true, $0) }
            + [("waiting", .permission, true, .detected), ("existing", .idle, true, .detected)]
            + ["dot-id", "dot-key", "dot-invalid", "dot-saved", "dot-locked", "dot-opened", "dot-copy-error"].map {
                ($0, Stage.ready, true, WatchStage.current)
            }
        for (name, stage, installed, watch) in cases + connectionCases {
            let status: DotStatus? = ["dot-opened", "dot-copy-error"].contains(name)
                ? .plugin : DotStatus.allCases.first { name == "dot-" + $0.rawValue }
            let saved = name == "dot-saved" || status != nil
            let form = DotForm(store: PreviewStore(locked: name == "dot-locked"), status: status ?? .idle)
            let page: SetupPage = name.hasPrefix("dot-") ? .dot : name.hasPrefix("usb-") ? .watch : .network
            if page == .dot {
                await form.open()
                if name == "dot-key" || name == "dot-invalid" || saved {
                    form.paste("tunnel_" + String(repeating: "x", count: 24))
                    await form.advance()
                }
                if name == "dot-invalid" { form.paste("wrong") }
                if saved {
                    form.paste("sk-" + String(repeating: "z", count: 48))
                    await form.advance()
                    if name == "dot-opened" || name == "dot-copy-error" {
                        form.openPlugins(copy: { _ in name == "dot-opened" }, open: { _ in true })
                    }
                }
            }
            let panel = ConnectionPanel(stage: stage, tailscale: installed, watch: watch,
                                        page: page, waitingForBrowser: name == "waiting", dot: form, showDot: {},
                                        back: {}, usbAction: {}, perform: {}, register: {})
                .padding(.vertical, 8).background(Color(nsColor: .windowBackgroundColor))
            let view = NSHostingView(rootView: panel)
            let size = view.fittingSize
            precondition(size.width < 460 && size.height < 500)
            view.frame = NSRect(origin: .zero, size: size)
            view.layoutSubtreeIfNeeded()
            let bitmap = view.bitmapImageRepForCachingDisplay(in: view.bounds)!
            view.cacheDisplay(in: view.bounds, to: bitmap)
            let data = bitmap.representation(using: .png, properties: [:])!
            try data.write(to: folder.appendingPathComponent(name + ".png"))
        }
    }
}
