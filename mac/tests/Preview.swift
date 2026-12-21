import SwiftUI

// Render the actual panel without launching the network helper.
@main @MainActor
struct Preview {
    static func main() throws {
        let app = NSApplication.shared
        let folder = URL(fileURLWithPath: CommandLine.arguments[1])
        app.applicationIconImage = NSImage(contentsOf: folder.appendingPathComponent("AppIcon.icns"))
        for stage in Stage.allCases {
            let panel = ConnectionPanel(stage: stage, perform: {}, register: {})
                .padding(.vertical, 8).background(Color(nsColor: .windowBackgroundColor))
            let view = NSHostingView(rootView: panel)
            let size = view.fittingSize
            precondition(size.width < 460 && size.height < 345)
            view.frame = NSRect(origin: .zero, size: size)
            view.layoutSubtreeIfNeeded()
            let bitmap = view.bitmapImageRepForCachingDisplay(in: view.bounds)!
            view.cacheDisplay(in: view.bounds, to: bitmap)
            let data = bitmap.representation(using: .png, properties: [:])!
            try data.write(to: folder.appendingPathComponent(stage.rawValue + ".png"))
        }
    }
}
