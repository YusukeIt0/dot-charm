import Foundation

@main
struct Check {
    @MainActor static func main() throws {
        let base = URL(fileURLWithPath: CommandLine.arguments[1])
        let dirs = try FileManager.default.contentsOfDirectory(at: base, includingPropertiesForKeys: nil)
            .filter { $0.pathExtension == "lproj" }
        precondition(dirs.count == 9)
        for dir in dirs {
            let bytes = try Data(contentsOf: dir.appendingPathComponent("Localizable.strings"))
            let labels = try PropertyListDecoder().decode([String: String].self, from: bytes)
            var keys = Set(["network", "show", "stop", "quit", "help", "register", "reopen"])
            keys.formUnion(["detectedTailscale", "back", "done", "browserReturn"])
            for stage in WatchStage.allCases {
                keys.insert(stage.rawValue)
                if let label = stage.button { keys.insert(label) }
            }
            for stage in Stage.allCases {
                keys.insert(stage.rawValue)
                keys.insert(stage.action)
                keys.insert(stage.helpKey)
            }
            precondition(Set(labels.keys) == keys && !labels.values.contains(""), dir.lastPathComponent)
            precondition(labels["idle"]!.contains("Tailscale"))
            precondition(labels["permission"]!.contains("Enable Funnel"))
            precondition(labels[Stage.permission.helpKey]!.contains("Tailscale"))
            if dir.lastPathComponent == "ja.lproj" {
                precondition(labels["network"] == "Dot charmと接続")
                precondition(!labels["permission"]!.contains("メンバー") && !labels["permission"]!.contains("ネットワーク"))
            }
        }
        for id in ["io.tailscale.ipn.macos", "io.tailscale.ipn.macsys"] {
            precondition(Tailscale.installed(application: { $0 == id }, executable: { _ in false }))
        }
        precondition(Tailscale.installed(application: { _ in false },
                                         executable: { $0 == "/opt/homebrew/bin/tailscaled" }))
        precondition(!Tailscale.installed(application: { _ in false }, executable: { _ in false }))
        precondition(WatchStage.detect(0) == .unplugged && WatchStage.detect(1) == .detected)
        precondition(Stage.allCases.filter { $0.action == "nextUSB" } == [.ready])
        let guide = Setup()
        precondition(!guide.showingWatch)
        guide.showWatch()
        precondition(guide.showingWatch && guide.watch == .unplugged)
        guide.showNetwork()
        precondition(!guide.showingWatch)
        precondition(WatchStage.detect(2) == .multiple && WatchStage.multiple.button == nil)
        precondition(WatchStage.detected.button == "inspectUSB")
        precondition(WatchStage.allCases.allSatisfy { !$0.busy || $0.button == nil })
        precondition(WatchStage.unsupported.button == nil)
        for stage in [WatchStage.current, .installed] {
            precondition(stage.button == "recheckUSB")
            precondition(stage.operation?.command == "inspect")
        }
        for stage in WatchStage.allCases {
            if let action = stage.operation?.command, action != "inspect" {
                precondition([.install, .blank, .update, .recover].contains(stage))
                precondition(action == stage.rawValue)
            }
        }
        let link = "https://login.tailscale.com/a/example"
        let event = try JSONDecoder().decode(Update.self, from: Data(
            #"{"state":"signin","link":"https://login.tailscale.com/a/example"}"#.utf8))
        precondition(event.browserURL?.absoluteString == link)
        precondition(Update(state: .permission, link: link).browserURL != nil)
        precondition(Update(state: .ready, link: link).browserURL == nil)
        var opened = 0
        let guided = Connection { url in
            precondition(url.absoluteString == link)
            opened += 1
            return true
        }
        guided.accept(Update(state: .permission, link: link))
        precondition(!guided.waitingForBrowser && opened == 0)
        guided.perform()
        precondition(guided.waitingForBrowser && opened == 1)
        guided.accept(Update(state: .permission, link: link))
        precondition(guided.waitingForBrowser && opened == 1)
        guided.accept(Update(state: .ready, link: nil))
        precondition(!guided.waitingForBrowser && opened == 1)
        let failed = Connection { _ in false }
        failed.accept(Update(state: .permission, link: link))
        failed.perform()
        precondition(!failed.waitingForBrowser && failed.stage == .unavailable)
        precondition(Stage.allCases.filter { $0.registration != nil } == [.idle, .registering])
        let setup = Connection()
        setup.register { _ in false }
        precondition(setup.stage == .idle)
        setup.register { $0.absoluteString == "https://login.tailscale.com/start" }
        precondition(setup.stage == .registering && setup.stage.action == "login")
        precondition(setup.stage.registration == Stage.idle.registration)
        for stage in [Stage.signature, .approval] {
            let target = Update(state: stage, link: "https://invalid.test").browserURL
            precondition(target?.absoluteString == "https://console.tailscale.com/admin/machines")
            precondition(stage.action == "machines")
        }
        precondition(Stage.unknown.action == "refresh")
        for url in ["http://login.tailscale.com/", "file:///tmp/example", "https://example.org/",
                    "https://login.tailscale.com.example.org/", "https://user@login.tailscale.com/"] {
            precondition(Update(state: .signin, link: url).browserURL == nil)
        }
        print("All screen labels and browser destinations passed")
    }
}
