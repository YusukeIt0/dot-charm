import SwiftUI
import Network

@main
@MainActor
final class App: NSObject, NSApplicationDelegate, NSMenuDelegate, NSWindowDelegate {
    private let paths = NWPathMonitor()
    private let network = Connection()
    private let setup = Setup()
    private let updates = MacUpdates()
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
        setup.bind(network, dot)
        setup.start()
        updates.start()
        paths.pathUpdateHandler = { [weak self] path in
            Task { @MainActor in self?.network.connectivity(path.status != .unsatisfied) }
        }
        paths.start(queue: .main)
        let pane = NSHostingController(rootView: Home(connection: network, setup: setup, dot: dot, session: dot.session, updates: updates))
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
        if !setup.stopped { network.resume() }
    }

    func menuNeedsUpdate(_ menu: NSMenu) {
        menu.removeAllItems()
        let busy = setup.watch.busy || dot.saving || updates.panel != nil
        if setup.enabled || setup.stopped {
            let label = Setup.statusLabel(network.stage, dot.session.status, stopped: setup.stopped)
            menu.addItem(withTitle: textFor(label), action: nil, keyEquivalent: "")
            menu.addItem(.separator())
        }
        menu.addItem(withTitle: textFor("show"), action: #selector(show), keyEquivalent: "").target = self
        if !busy {
            if setup.enabled || setup.stopped {
                menu.addItem(withTitle: textFor("settings"), action: #selector(settings), keyEquivalent: "").target = self
            } else {
                menu.addItem(withTitle: textFor("nextUSB"), action: #selector(watch), keyEquivalent: "").target = self
            }
            if setup.stopped {
                menu.addItem(withTitle: textFor("resume"), action: #selector(resume), keyEquivalent: "").target = self
            } else if !network.stage.beforeSignIn {
                menu.addItem(withTitle: textFor("stop"), action: #selector(stop), keyEquivalent: "").target = self
            }
        }
        menu.addItem(.separator())
        menu.addItem(withTitle: textFor("quit"), action: #selector(quit), keyEquivalent: "q").target = self
    }

    @objc private func show() {
        NSApp.activate(ignoringOtherApps: true)
        window.makeKeyAndOrderFront(nil)
        window.deminiaturize(nil)
    }
    @objc private func watch() {
        guard updates.panel == nil, !dot.saving, !setup.watch.busy else { return }
        setup.leaveForUSB(dot)
        show()
    }
    @objc private func settings() {
        guard updates.panel == nil, !dot.saving else { return }
        setup.showSettings(dot)
        show()
    }
    @objc private func resume() {
        guard updates.panel == nil else { return }
        setup.startOverNetwork(network)
        show()
    }
    @objc private func stop() {
        guard updates.panel == nil else { return }
        setup.stop(network, dot)
        show()
    }
    @objc private func quit() { NSApp.terminate(nil) }
    func windowWillClose(_ notification: Notification) {
        if updates.panel != nil { updates.close(); return }
        setup.dismiss(network.stage, dot)
    }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        if setup.watch.busy || dot.saving { show(); return .terminateCancel }
        return .terminateNow
    }
    func applicationWillTerminate(_ notification: Notification) { paths.cancel(); dot.session.stop(); network.shutdown() }
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        show()
        return true
    }
}
