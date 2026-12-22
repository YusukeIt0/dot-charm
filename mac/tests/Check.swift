import Foundation

@main
struct Check {
    // A live, quiet network helper must not stall Dot or require either writer to exit.
    @MainActor static func checkDotPipe() async throws {
        let network = Pipe(), dot = Pipe()
        let idle = Task {
            for try await _ in network.fileHandleForReading.bytes.lines {}
        }
        try await Task.sleep(nanoseconds: 100_000_000)
        let signals = DotSignal.stream(from: dot.fileHandleForReading)
        let timeout = Task {
            try await Task.sleep(nanoseconds: 3_000_000_000)
            preconditionFailure("Dot blocked behind an idle pipe")
        }
        var reader = signals.makeAsyncIterator()
        try dot.fileHandleForWriting.write(contentsOf: Data("set".utf8))
        try dot.fileHandleForWriting.write(contentsOf: Data("up\nwaiting\n".utf8))
        let first = await reader.next()
        let second = await reader.next()
        precondition(first == .setup && second == .waiting)
        try dot.fileHandleForWriting.write(contentsOf: Data("fetchPet\npetWaiting\npetDone\npetSame\npetFailed\n".utf8))
        for expected in [DotSignal.fetchPet, .petWaiting, .petDone, .petSame, .petFailed] {
            let value = await reader.next()
            precondition(value == expected)
        }
        try dot.fileHandleForWriting.write(contentsOf: Data("unknown\nconfirmed\n".utf8))
        let invalid = await reader.next()
        precondition(invalid == nil)
        timeout.cancel()
        try dot.fileHandleForWriting.close()
        try network.fileHandleForWriting.close()
        try await idle.value
    }

    @MainActor static func main() async throws {
        try await checkDotPipe()
        let languageCases = [
            "en-GB": "en", "ja-JP": "ja", "ko-KR": "ko", "fr-CA": "fr",
            "de-CH": "de", "es-MX": "es", "it-IT": "it", "zh-TW": "zh-Hant",
            "zh-HK": "zh-Hant", "zh-MO": "zh-Hant", "zh-CN": "zh-Hans",
            "zh-SG": "zh-Hans", "zh-Hant-CN": "zh-Hant", "zh-Hans-TW": "zh-Hans",
            "pt-BR": "en", "th-TH": "en"
        ]
        for (identifier, expected) in languageCases {
            precondition(MacLanguage.select([identifier, "ja-JP"]) == expected, identifier)
        }
        precondition(MacLanguage.select([]) == "en")
        let base = URL(fileURLWithPath: CommandLine.arguments[1])
        let dirs = try FileManager.default.contentsOfDirectory(at: base, includingPropertiesForKeys: nil)
            .filter { $0.pathExtension == "lproj" }
        precondition(dirs.count == 9)
        for dir in dirs {
            let bytes = try Data(contentsOf: dir.appendingPathComponent("Localizable.strings"))
            let labels = try PropertyListDecoder().decode([String: String].self, from: bytes)
            var keys = Set(["network", "show", "stop", "quit", "help", "register", "reopen"])
            keys.formUnion(["detectedTailscale", "back", "nextDot", "dotPlatform", "dotIDGuide",
                            "dotID", "dotIDHelp", "dotKeyGuide", "dotKey", "dotKeyHelp", "dotPaste",
                            "dotNext", "dotSave", "dotEdit", "dotSaved", "dotBadID", "dotBadKey",
                            "dotReadError", "dotSaveError", "dotPageError"])
            keys.formUnion(["settings", "macApp", "connected", "notConnected", "watchSeen"])
            keys.formUnion(["watchUnknown", "watchSilent", "macStep", "watchStep", "dotSettings"])
            keys.formUnion(["watchSettings", "resume", "stopped", "manualOnly", "autoRetry"])
            keys.formUnion(["incomplete", "dotNextStep", "continueSetup", "welcome", "howToTalk"])
            keys.formUnion(["begin", "keyRejected", "replaceKey", "idTitle", "keyTitle"])
            keys.formUnion(["loginExisting", "registerNew", "loginService", "uninstall", "removeTitle"])
            keys.formUnion(["syncPet", "syncFirst", "syncChecking", "syncChanges", "syncWaiting", "syncWiFi", "syncHome", "syncDone", "syncApplied", "syncClose", "syncSame", "syncMatches", "syncFailed", "syncKept"])
            keys.formUnion(["watchInstall", "watchConfirm", "watchInfo", "watchRetry"])
            keys.formUnion(WatchUpdate.allCases.map(\.rawValue))
            precondition(labels["watchInfo"]!.contains("USB"))
            keys.formUnion(["macAvailable", "macUpdate", "macConfirm", "macKeep", "macRestart"])
            keys.formUnion(["macInstalling", "macCurrent", "macFailed", "macIncompatible"])
            keys.formUnion(["removeDetails", "removeFailed"])
            keys.formUnion(["idIntro", "keyIntro", "pluginIntro", "ownID", "ownKey"])
            keys.formUnion(["pasteID", "pasteKey", "chooseAccess"])
            keys.formUnion(DotStatus.allCases.map(\.rawValue))
            keys.formUnion(["resultPending", "resultUnknown", "dotAdded", "dotOpen", "dotCopy", "dotCopied", "dotPrompt"])
            keys.formUnion(["dotCopyOpen", "dotRecopy", "dotCopyError"])
            keys.formUnion(["watchWiFiTitle", "watchWiFiGuide", "petWaiting", "petDone"])
            precondition(labels["petWaiting"]!.contains("Wi-Fi") && labels["petWaiting"]!.contains("Pet"))
            precondition(labels["petDone"]!.contains("Pet"))
            let wifi = labels["watchWiFiGuide"]!.components(separatedBy: "\n")
            precondition(labels["dotConfirmed"]!.contains("Wi-Fi"))
            precondition(labels["watchWiFiTitle"]!.contains("Wi-Fi"))
            precondition(wifi.count == 4 && wifi.allSatisfy { !$0.isEmpty })
            precondition(wifi[1].contains("Wi-Fi") && wifi[1].contains("GHz"))
            let plugin = labels["dotPlugin"]!.components(separatedBy: "\n")
            precondition(plugin.count == 6 && plugin.allSatisfy { !$0.isEmpty })
            precondition(plugin[0].contains("MCP") && !plugin[0].contains("+") && !plugin[0].contains("＋"))
            precondition(plugin[1].contains("Dot charm") && plugin[2].contains("ID"))
            precondition(plugin[5].contains("Dot charm"))
            precondition(labels["dotCopyOpen"]!.contains("ChatGPT") && labels["dotCopyOpen"]!.contains("ID"))
            precondition(labels["dotRecopy"]!.contains("ID"))
            precondition(["charm.connection_check", "confirm_charm_connection", "request_id", "include_pet", "Pet", "standard", "unavailable", "accept_messages", "reply_to_charm", "send_message_to_charm"].allSatisfy {
                labels["dotPrompt"]!.contains($0)
            })
            precondition(!labels["dotPrompt"]!.contains("sk-"))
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
            let steps = labels["dotIDGuide"]!.components(separatedBy: "\n")
            precondition(steps.count == 3 && steps[0].contains("Create tunnel"))
            precondition(steps[1].contains("Dot charm") && steps[2].contains("Dot charm"))
            precondition(steps[2].filter { $0 == "⧉" }.count == 1)
            precondition(labels["dotIDHelp"]!.contains(labels["dotPlatform"]!))
            precondition(labels["dotIDHelp"]!.contains("Dot charm"))
            for key in ["current", "installed"] {
                precondition(!labels[key]!.contains("\n"))
            }
            let keySteps = labels["dotKeyGuide"]!.components(separatedBy: "\n")
            precondition(keySteps.count == 6 && keySteps.allSatisfy { !$0.isEmpty }, dir.lastPathComponent)
            precondition(keySteps[0].contains("Create new secret key"))
            precondition(keySteps[1].contains("Project") && keySteps[1].contains("Default project"))
            precondition(keySteps[3].contains("Restricted"))
            precondition(keySteps[4].contains("Tunnels") && keySteps[4].contains("Use"))
            let keyHelp = labels["dotKeyHelp"]!
            precondition(["You", "Use", "Read"].allSatisfy { keyHelp.contains($0) })
            if dir.lastPathComponent == "ja.lproj" {
                precondition(labels["network"] == "Dot charmと接続")
                precondition(labels["dotSaved"] == "設定を保存しました。")
                precondition(labels["dotEdit"] == "IDとキーを編集")
                precondition(labels["dotFailed"] == "接続できませんでした。")
                precondition(labels["again"] == "再試行")
                precondition(labels["nextDot"] == "Dotと接続")
                precondition(wifi[0].contains("黄色") && wifi[0].contains("青") && wifi[0].contains("同時"))
                precondition(wifi[2].contains("パスワード") && wifi[2].contains("「接続」"))
                precondition(wifi[3].contains("「接続済み」"))
                precondition(plugin[0] == "「追加」→「カスタムMCPサーバーを追加」")
                precondition(plugin[2].contains("トンネル") && plugin[2].contains("貼り付け"))
                precondition(plugin[3].contains("認証なし") && plugin[4].contains("同意"))
                precondition(plugin[5] == "「プラグインとして作成」→「Dot charmに接続」")
                precondition(keySteps[2].contains("有効期限"))
                precondition(keySteps[3].contains("下にスクロール") && keySteps[5].contains("コピー"))
                precondition(["名前", "省略", "自動", "一度しか"].allSatisfy { keyHelp.contains($0) })
                precondition(labels["installed"] == "ファームウェアの書き込みと起動を確認しました。")
                precondition(labels["writing"]!.hasPrefix("ファームウェアの書き込み中"))
                precondition(labels["detected"]!.contains("再起動"))
                precondition(labels["permission"] == "「Enable Funnel」を押して戻ってください。")
            }
        }
        for id in ["io.tailscale.ipn.macos", "io.tailscale.ipn.macsys"] {
            precondition(Tailscale.installed(application: { $0 == id }, executable: { _ in false }))
        }
        precondition(Tailscale.installed(application: { _ in false },
                                         executable: { $0 == "/opt/homebrew/bin/tailscaled" }))
        precondition(!Tailscale.installed(application: { _ in false }, executable: { _ in false }))
        precondition(WatchStage.detect(0) == .unplugged && WatchStage.detect(1) == .detected)
        precondition(Stage.preparing.action == "cancel" && Stage.modelError.action == "again")
        precondition(DotStatus.waiting.receiving(.enableVoice) == .enableVoice)
        precondition(Stage.allCases.filter { $0.action == "nextUSB" } == [.ready])
        let suite = "DotCharmTests." + UUID().uuidString
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let guide = Setup(defaults: defaults)
        precondition(guide.page == .network)
        guide.showWatch()
        precondition(guide.page == .watch && guide.watch == .unplugged)
        guide.showDot()
        precondition(guide.page == .watch && !guide.canResumeDot)
        precondition(WatchStage.allCases.filter(\.verified) == [.current, .installed])
        defaults.set(true, forKey: "DotSetupStarted")
        let returning = Setup(defaults: defaults)
        let network = Connection(defaults: defaults)
        let dot = DotForm(store: SampleStore())
        returning.bind(network, dot)
        returning.showDot()
        precondition(returning.page == .network)
        network.accept(Update(state: .ready))
        returning.showDot()
        precondition(returning.page == .dot && returning.canResumeDot)
        returning.showWatch()
        precondition(returning.page == .watch)
        guide.showNetwork()
        precondition(guide.page == .network)
        await checkDot()
        await checkHome()
        precondition(WatchStage.detect(2) == .multiple && WatchStage.multiple.button == nil)
        precondition(!WatchStage.needsNetwork.verified && WatchStage.needsNetwork.operation?.command == "inspect")
        precondition(WatchStage.detected.button == "inspectUSB")
        precondition(WatchStage.allCases.allSatisfy { !$0.busy || $0.button == nil })
        precondition(WatchStage.unsupported.button == nil)
        for stage in WatchStage.allCases {
            precondition(stage.onOpen(fromMenu: false) == stage)
            let menu = stage.onOpen(fromMenu: true)
            if stage.verified {
                precondition(stage.button == nil && stage.operation == nil)
                precondition(menu == .detected && menu.operation?.command == "inspect")
            } else {
                precondition(menu == stage)
            }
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
        let pending = try JSONDecoder().decode(Update.self, from: Data(#"{"state":"ready","pet":"waiting"}"#.utf8))
        guided.accept(pending)
        precondition(guided.petDelivery?.message == "petWaiting")
        guided.accept(Update(state: .ready, pet: .delivered))
        precondition(guided.petDelivery?.message == "petDone")
        guided.accept(Update(state: .offline, pet: .delivered))
        precondition(guided.petDelivery == nil)
        guided.accept(Update(state: .ready))
        precondition(guided.petDelivery == nil)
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

// No real credentials, Keychain calls, browser windows or network requests.
private final class SampleStore: DotStore, @unchecked Sendable {
    var pair: DotCredentials?
    var denyRead = false
    var denyWrite = false
    func load() throws -> DotCredentials? {
        if denyRead { throw DotKeychain.Failure.unavailable }
        return pair
    }
    func save(_ value: DotCredentials, replacing: Bool) throws {
        precondition(replacing == (pair != nil))
        if denyWrite { throw DotKeychain.Failure.unavailable }
        pair = value
    }
}

extension Check {
    @MainActor static func checkDraftRecovery() async {
        let suite = "DraftTests." + UUID().uuidString
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let setup = Setup(defaults: defaults)
        let network = Connection(defaults: defaults)
        let store = SampleStore()
        let form = DotForm(store: store)
        setup.bind(network, form)
        defaults.set(true, forKey: "ResumeNetwork")
        network.accept(Update(state: .ready))
        setup.applyWatchStage(.current, beganReady: true)
        setup.showDot()
        await form.open()

        let id = "tunnel_" + String(repeating: "d", count: 24)
        let key = "sk-" + String(repeating: "k", count: 32)
        for (step, value) in [(DotStep.tunnel, id), (.key, key)] {
            precondition(form.step == step)
            form.input = value
            for state in [Stage.offline, .checking, .retry, .ready] {
                network.accept(Update(state: state))
                precondition(setup.page == .dot && form.step == step && form.input == value)
                precondition(!setup.enabled && form.session.status == .idle && store.pair == nil)
            }
            if step == .tunnel { await form.advance() }
        }
        network.accept(Update(state: .offline))
        form.back { preconditionFailure() }
        precondition(form.step == .tunnel && form.input == id)
        form.back { setup.showWiFi() }
        precondition(setup.page == .network && form.input.isEmpty && store.pair == nil)
    }

    @MainActor static func checkHome() async {
        await checkDraftRecovery()
        let suite = "HomeTests." + UUID().uuidString
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let store = SampleStore()
        // Cancel during first sign-in or model preparation must not act like Stop.
        for stage in [Stage.checking, .preparing] {
            let setup = Setup(defaults: defaults)
            let connection = Connection(defaults: defaults)
            let draft = DotForm(store: store)
            setup.bind(connection, draft)
            defaults.set(true, forKey: "ResumeNetwork")
            connection.accept(Update(state: stage))
            setup.performNetwork(connection, draft)
            precondition(connection.stage == .idle && setup.page == .network && !setup.stopped)
            let relaunch = Setup(defaults: defaults)
            let next = Connection(defaults: defaults)
            relaunch.bind(next, draft)
            precondition(!next.enabled && !next.wasStopped && !relaunch.stopped && relaunch.page == .network)
        }
        let network = Connection(defaults: defaults) { _ in preconditionFailure("unexpected browser") }
        let dot = DotForm(store: store, status: .starting)
        let first = Setup(defaults: defaults)
        first.bind(network, dot)
        precondition(first.page == .network && !first.enabled && !first.stopped)
        first.leaveForUSB(dot)
        first.applyWatchStage(.current, beganReady: false)
        first.showWiFi()
        first.showDot()
        first.openDot(dot, connect: true)
        precondition(!first.paired && first.page == .network && !first.canResumeDot)
        let usbOnly = Setup(defaults: defaults)
        let offline = Connection(defaults: defaults)
        let unused = DotForm(store: store)
        usbOnly.bind(offline, unused)
        precondition(usbOnly.page == .network && !usbOnly.stopped && !offline.enabled)
        defaults.set(true, forKey: "ResumeNetwork")
        network.accept(Update(state: .ready))
        precondition(first.page == .watch)
        first.applyWatchStage(.current, beganReady: false)
        precondition(first.watch == .detected && !first.paired)
        for operation in [WatchStage.inspecting, .writing, .restoring] {
            first.applyWatchStage(operation, beganReady: true)
            for stage in [Stage.offline, .retry, .checking, .ready] {
                network.accept(Update(state: stage))
                precondition(first.page == .watch && first.watch == operation && first.watch.busy)
            }
            first.applyWatchStage(.usbRetry, beganReady: true)
            precondition(first.page == .watch && !first.watch.busy && !first.paired)
        }
        first.applyWatchStage(.writing, beganReady: true)
        network.accept(Update(state: .offline))
        first.applyWatchStage(.installed, beganReady: true)
        precondition(first.page == .network && !first.paired && !first.watch.busy)
        network.accept(Update(state: .ready))
        precondition(first.page == .watch)
        first.applyWatchStage(.current, beganReady: true)
        precondition(first.page == .wifi && first.paired)
        first.showDot()
        precondition(first.page == .dot && !first.enabled)
        // A previous build recorded only a wizard visit.
        let interrupted = Setup(defaults: defaults)
        let other = Connection(defaults: defaults)
        let incomplete = DotForm(store: store)
        interrupted.bind(other, incomplete)
        other.accept(Update(state: .ready))
        precondition(interrupted.page == .interrupted && !interrupted.enabled)
        dot.session.receive(.waiting)
        precondition(!first.enabled)
        dot.session.receive(.confirmed)
        precondition(first.enabled && first.page == .welcome)
        first.returnToMain(.ready, dot)
        precondition(first.page == .home)
        first.showSettings(dot)
        first.showUninstall()
        precondition(first.page == .uninstall)
        first.cancelUninstall()
        precondition(first.page == .settings && first.enabled)
        first.showWatch(fromMenu: true)
        precondition(first.maintenance && first.page == .watch && first.watch == .detected)
        first.returnToMain(.ready, dot)
        precondition(first.page == .home && dot.session.status == .confirmed)
        // Cancelling an edit must not leave the recovery page loading forever.
        store.pair = DotCredentials(tunnelID: "tunnel_" + String(repeating: "x", count: 24),
                                    apiKey: "sk-" + String(repeating: "z", count: 48))
        first.showSettings(dot)
        first.openDot(dot, connect: false, edit: true)
        first.dismiss(.ready, dot)
        precondition(!first.editing && first.page == .home && dot.input.isEmpty)
        dot.session.receive(.setup)
        precondition(first.page == .dot && dot.session.status == .request)
        for _ in 0..<100 where dot.step == .loading {
            try? await Task.sleep(nanoseconds: 10_000_000)
        }
        precondition(dot.step == .saved && dot.input.isEmpty)
        dot.session.back()
        precondition(dot.session.status == .plugin)
        dot.session.receive(.waiting)
        dot.session.receive(.confirmed)
        precondition(first.page == .home)
        network.accept(Update(offer: 7, state: .ready, watch: .recent))
        precondition(network.watchOffer == 7)
        precondition(network.watchContact == .recent)
        for step in WatchUpdate.allCases {
            network.accept(Update(watchUpdate: step, state: .ready, watch: .recent))
            precondition(network.watchUpdate == step)
            precondition(step.retry == (step == .watchOffline || step == .watchFailed))
        }
        network.accept(Update(watchUpdate: .watchUnconfirmed, state: .ready, watch: .silent))
        precondition(network.watchUpdate == .watchUnconfirmed && network.watchOffer == nil)
        network.accept(Update(offer: 7, watchUpdate: .watchUpdated, state: .ready, watch: .silent))
        precondition(network.watchOffer == nil && network.watchUpdate == nil)
        precondition(network.watchContact == .silent)
        network.connectivity(false)
        precondition(network.stage == .offline && first.page == .home && dot.session.status == .confirmed)
        // One live Dot session survives a sequence of transient relay states.
        for stage in [Stage.checking, .retry, .offline] {
            first.networkChanged(stage, dot)
            first.networkChanged(.ready, dot)
            precondition(dot.session.status == .confirmed && first.page == .home)
        }
        precondition(Setup.statusLabel(.offline, .confirmed, stopped: false) != "connected")
        let launch = Setup(defaults: defaults)
        let newNetwork = Connection(defaults: defaults)
        let returning = DotForm(store: store, status: .starting)
        launch.bind(newNetwork, returning)
        precondition(launch.page == .home && launch.enabled && !launch.stopped)
        for state in DotStatus.allCases {
            precondition((Setup.statusLabel(.ready, state, stopped: false) == "connected") == (state == .confirmed))
            precondition(Setup.statusLabel(.ready, state, stopped: true) == "stopped")
        }
        newNetwork.accept(Update(state: .ready))
        returning.session.receive(.waiting)
        returning.session.receive(.confirmed)
        precondition(launch.page == .home)
        returning.session.receive(.keyRejected)
        precondition(returning.session.status == .keyRejected && launch.page == .dot)
        for _ in 0..<100 where returning.step == .loading {
            try? await Task.sleep(nanoseconds: 10_000_000)
        }
        let saved = store.pair?.apiKey
        for closeWindow in [true, false] {
            returning.edit(keyOnly: true)
            precondition(returning.step == .key && returning.input.isEmpty)
            returning.input = "unsaved replacement"
            launch.showSettings(returning)
            precondition(launch.page == .settings && returning.input.isEmpty)
            if closeWindow { launch.dismiss(.ready, returning) }
            else { launch.returnToMain(.ready, returning) }
            for _ in 0..<100 where returning.step == .loading {
                try? await Task.sleep(nanoseconds: 10_000_000)
            }
            precondition(launch.page == .dot && returning.step == .saved && returning.input.isEmpty)
            precondition(returning.session.status == .keyRejected && store.pair?.apiKey == saved)
        }
        launch.stop(newNetwork, returning)
        let stopped = Setup(defaults: defaults)
        stopped.bind(newNetwork, returning)
        precondition(stopped.page == .stopped && !newNetwork.enabled && stopped.stopped)
        newNetwork.accept(Update(state: .ready))
        precondition(returning.session.status == .idle && stopped.page == .stopped)
        let apps = URL(fileURLWithPath: "/Applications")
        precondition(AppRemoval.installed(apps.appendingPathComponent("Dot charm.app"), applications: [apps]))
        for name in ["Other.app", "nested/Dot charm.app", "../Dot charm.app"] {
            precondition(!AppRemoval.installed(apps.appendingPathComponent(name), applications: [apps]))
        }
        print("Home, setup checkpoints, stop, current session, watch and removal checks passed")
    }

    @MainActor static func checkDot() async {
        let store = SampleStore()
        let form = DotForm(store: store)
        let id = "tunnel_" + String(repeating: "x", count: 24)
        let key = "sk-" + String(repeating: "z", count: 48)
        await form.open()
        precondition(form.step == .tunnel && form.input.isEmpty)
        let pages = DotStep.allCases.compactMap { $0.url?.absoluteString }
        precondition(pages == ["https://platform.openai.com/settings/organization/tunnels",
                               "https://platform.openai.com/settings/organization/api-keys"])
        form.openPage { _ in false }
        precondition(form.issue == "dotPageError")
        form.paste(key)
        precondition(form.issue == "dotBadID" && form.input.isEmpty)
        form.input = id + "/other"
        await form.advance()
        precondition(form.step == .tunnel && store.pair == nil)
        form.paste(" \n" + id + " ")
        await form.advance()
        precondition(form.step == .key && form.input.isEmpty && store.pair == nil)
        form.paste(id)
        precondition(form.issue == "dotBadKey")
        for invalid in ["", id, "sk-short", "sk-admin-" + key, key + " space", key + "\n" + id] {
            form.input = invalid
            await form.advance()
            precondition(form.step == .key && form.issue == "dotBadKey" && store.pair == nil)
        }
        form.paste(key)
        form.back { preconditionFailure() }
        precondition(form.step == .tunnel && form.input == id && store.pair == nil)
        await form.advance()
        form.paste(key + "\n")
        await form.advance()
        precondition(form.step == .saved && form.input.isEmpty && store.pair?.tunnelID == id && store.pair?.apiKey == key)
        let restored = DotForm(store: store)
        await restored.open()
        precondition(restored.step == .saved && restored.input.isEmpty)
        restored.edit()
        precondition(restored.step == .tunnel && restored.input == id)
        restored.input = id + "2"
        restored.back { preconditionFailure() }
        precondition(restored.step == .saved && store.pair?.tunnelID == id)
        restored.edit()
        restored.paste(id + "2")
        await restored.advance()
        precondition(restored.input.isEmpty)
        restored.paste(key + "2")
        store.denyWrite = true
        await restored.advance()
        precondition(restored.issue == "dotSaveError" && store.pair?.tunnelID == id && store.pair?.apiKey == key)
        store.denyWrite = false
        await restored.advance()
        precondition(restored.step == .saved && store.pair?.tunnelID == id + "2" && store.pair?.apiKey == key + "2")
        store.denyRead = true
        await restored.open()
        precondition(restored.step == .locked && restored.input.isEmpty)
        await restored.advance()
        precondition(restored.step == .locked && store.pair?.tunnelID == id + "2")
        store.denyRead = false
        await restored.open()
        precondition(restored.step == .saved)
        let guide = DotForm(store: store, status: .plugin)
        let neverCopy: (String) -> Bool = { _ in preconditionFailure() }
        let neverOpen: (URL) -> Bool = { _ in preconditionFailure() }
        guide.openPlugins(copy: neverCopy, open: neverOpen)
        await guide.open()
        guide.openPlugins(copy: { _ in false }, open: neverOpen)
        precondition(!guide.session.opened && guide.issue == "dotCopyError")
        var clipboard = ""
        let copy: (String) -> Bool = { clipboard = $0; return true }
        guide.openPlugins(copy: copy) { url in
            precondition(clipboard == id + "2" && url == DotSession.plugins)
            return true
        }
        precondition(guide.issue == nil && guide.session.opened)
        clipboard = ""
        precondition(guide.copyTunnelID(copy) && clipboard == id + "2")
        guide.session.request()
        precondition(!guide.copyTunnelID(neverCopy))
        let existing = DotForm(store: store, status: .plugin)
        await existing.open()
        existing.session.request()
        precondition(existing.session.status == .request && !existing.session.opened)
        precondition(store.pair?.apiKey == key + "2")
        precondition(DotStatus.starting.receiving(.confirmed) == .failed)
        precondition(DotStatus.starting.receiving(.waiting) == .waiting)
        let session = DotSession(status: .starting)
        session.receive(.setup)
        precondition(session.status == .plugin && !session.opened)
        session.showPlugins { $0.absoluteString == "https://chatgpt.com/plugins" }
        precondition(session.opened)
        session.request()
        session.copyRequest { true }
        precondition(session.status == .request && session.copied)
        session.back()
        precondition(session.status == .plugin && !session.copied)
        session.request()
        session.receive(.waiting)
        session.receive(.confirmed)
        precondition(session.status == .confirmed)
        session.receive(.setup)
        precondition(session.status == .plugin && !session.opened)
        session.stop()
        precondition(session.status == .idle)
        store.denyRead = true
        await restored.connect()
        precondition(restored.session.status == .failed && restored.step == .saved)
        restored.edit()
        precondition(restored.step == .tunnel && restored.session.status == .idle)
        print("Dot setup navigation, validation, save, replacement and recovery passed")
    }
}
