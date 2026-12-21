import SwiftUI

@main
@MainActor
final class App: NSObject, NSApplicationDelegate, NSMenuDelegate, NSWindowDelegate {
    private let network = Connection()
    private let setup = Setup()
    private let dot = DotForm()
    private var window: NSWindow!
    private var item: NSStatusItem!

    static func main() {
        let app = NSApplication.shared
        let delegate = App()
        app.delegate = delegate
        withExtendedLifetime(delegate) { app.run() }
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        item.button?.image = NSImage(systemSymbolName: "stopwatch", accessibilityDescription: "Dot charm")
        item.button?.toolTip = "Dot charm"
        let menu = NSMenu()
        menu.delegate = self
        item.menu = menu
        setup.start()
        let pane = NSHostingController(rootView: Home(connection: network, setup: setup, dot: dot))
        pane.sizingOptions = [.preferredContentSize, .intrinsicContentSize]
        window = NSWindow(contentViewController: pane)
        window.delegate = self
        window.title = "Dot charm"
        window.styleMask = [.titled, .closable, .miniaturizable]
        window.titleVisibility = .hidden
        window.titlebarAppearsTransparent = true
        window.isReleasedWhenClosed = false
        window.setContentSize(pane.view.fittingSize)
        window.center()
        show()
        network.resume()
    }

    func menuNeedsUpdate(_ menu: NSMenu) {
        menu.removeAllItems()
        menu.addItem(withTitle: textFor("show"), action: #selector(show), keyEquivalent: "").target = self
        menu.addItem(withTitle: textFor("nextUSB"), action: #selector(watch), keyEquivalent: "").target = self
        if network.stage == .ready && setup.canResumeDot {
            menu.addItem(withTitle: textFor("nextDot"), action: #selector(showDot), keyEquivalent: "").target = self
        }
        if !network.stage.beforeSignIn {
            menu.addItem(withTitle: textFor("stop"), action: #selector(stop), keyEquivalent: "").target = self
        }
        menu.addItem(.separator())
        menu.addItem(withTitle: textFor("quit"), action: #selector(quit), keyEquivalent: "q").target = self
    }

    @objc private func show() {
        NSApp.activate(ignoringOtherApps: true)
        window.makeKeyAndOrderFront(nil)
        window.deminiaturize(nil)
    }
    @objc private func watch() { setup.showWatch(fromMenu: true); show() }
    @objc private func showDot() { setup.showDot(); show() }
    @objc private func stop() { dot.session.stop(); network.stop(); setup.showNetwork(); show() }
    @objc private func quit() { NSApp.terminate(nil) }
    func windowWillClose(_ notification: Notification) {
        // Leaving the window must discard an unfinished credential entry.
        if setup.page == .dot { setup.showWatch() }
    }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        if setup.watch.busy { show(); return .terminateCancel }
        return .terminateNow
    }
    func applicationWillTerminate(_ notification: Notification) { dot.session.stop(); network.shutdown() }
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        show()
        return true
    }
}
