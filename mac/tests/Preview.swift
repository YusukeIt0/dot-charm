import SwiftUI

// Render the actual panel without launching the network helper.
@main @MainActor
struct Preview {
    static func main() throws {
        let app = NSApplication.shared
        let folder = URL(fileURLWithPath: CommandLine.arguments[1])
        app.applicationIconImage = NSImage(contentsOf: folder.appendingPathComponent("AppIcon.icns"))
        let cases = Stage.allCases.map { ($0.rawValue, $0, false, WatchStage.unplugged) }
            + WatchStage.allCases.map { ("usb-" + $0.rawValue, Stage.idle, true, $0) }
            + [("waiting", .permission, true, .detected), ("existing", .idle, true, .detected)]
        for (name, stage, installed, watch) in cases {
            let panel = ConnectionPanel(stage: stage, tailscale: installed, watch: watch,
                                        showingWatch: name.hasPrefix("usb-"), waitingForBrowser: name == "waiting",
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
